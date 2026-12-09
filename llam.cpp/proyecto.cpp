#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <iostream>
#include <string>
#include <thread>
#include <chrono>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <vector>
#include <fstream>
#include <ctime>
#include <iterator>
#include <filesystem>
#include <array>
#include <cctype>

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "ws2_32.lib")
#endif

constexpr unsigned short PUERTO_PANEL_GPU = 9090;

struct GpuStats {
    std::string name = "No disponible";
    int temperature = 0;
    int utilization = 0;
    int memoryUsed = 0;
    int memoryTotal = 0;
    double powerDraw = 0.0;
    double powerLimit = 0.0;
    int fanSpeed = 0;
};

struct SystemStats {
    int cpuUsage = 0;
    unsigned long long ramUsed = 0;
    unsigned long long ramTotal = 0;
    double cpuTemperature = -1.0;
    double cpuPower = -1.0;
};

std::string Recortar(const std::string& value) {
    const size_t first = value.find_first_not_of(" \t\r\n");
    const size_t last = value.find_last_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    return value.substr(first, last - first + 1);
}

std::string HostLlama() {
    const char* configuredHost = std::getenv("LLAMA_HOST");
    return configuredHost && *configuredHost ? configuredHost : "127.0.0.1";
}

unsigned short PuertoLlama() {
    const char* configuredPort = std::getenv("LLAMA_PORT");
    if (!configuredPort || !*configuredPort) {
        return 8081;
    }

    const long port = std::strtol(configuredPort, nullptr, 10);
    return port >= 1 && port <= 65535 ? static_cast<unsigned short>(port) : 8081;
}

bool ConsultarGpu(GpuStats& stats) {
    FILE* pipe = _popen(
        "nvidia-smi --query-gpu=name,temperature.gpu,utilization.gpu,memory.used,memory.total,power.draw,power.limit,fan.speed --format=csv,noheader,nounits",
        "r");
    if (!pipe) {
        return false;
    }

    char buffer[512] = {};
    std::string line;
    if (fgets(buffer, sizeof(buffer), pipe)) {
        line = buffer;
    }
    _pclose(pipe);

    std::vector<std::string> fields;
    std::stringstream stream(line);
    std::string field;
    while (std::getline(stream, field, ',')) {
        fields.push_back(Recortar(field));
    }
    if (fields.size() < 8) {
        return false;
    }

    try {
        stats.name = fields[0];
        stats.temperature = std::stoi(fields[1]);
        stats.utilization = std::stoi(fields[2]);
        stats.memoryUsed = std::stoi(fields[3]);
        stats.memoryTotal = std::stoi(fields[4]);
        stats.powerDraw = std::stod(fields[5]);
        stats.powerLimit = std::stod(fields[6]);
        stats.fanSpeed = fields[7] == "[Not Supported]" ? 0 : std::stoi(fields[7]);
    } catch (...) {
        return false;
    }
    return true;
}

SystemStats ConsultarSistema() {
    static ULARGE_INTEGER idleAnterior{}, kernelAnterior{}, userAnterior{};
    static bool primeraLectura = true;
    FILETIME idleTime{}, kernelTime{}, userTime{};
    SystemStats stats;

    if (GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
        ULARGE_INTEGER idleTicks{}, kernel{}, user{};
        idleTicks.LowPart = idleTime.dwLowDateTime;
        idleTicks.HighPart = idleTime.dwHighDateTime;
        kernel.LowPart = kernelTime.dwLowDateTime;
        kernel.HighPart = kernelTime.dwHighDateTime;
        user.LowPart = userTime.dwLowDateTime;
        user.HighPart = userTime.dwHighDateTime;

        if (!primeraLectura) {
            const unsigned long long total = (kernel.QuadPart - kernelAnterior.QuadPart) + (user.QuadPart - userAnterior.QuadPart);
            const unsigned long long idleDelta = idleTicks.QuadPart - idleAnterior.QuadPart;
            if (total > 0) {
                stats.cpuUsage = static_cast<int>(((total - idleDelta) * 100) / total);
            }
        }
        idleAnterior = idleTicks;
        kernelAnterior = kernel;
        userAnterior = user;
        primeraLectura = false;
    }

    MEMORYSTATUSEX memoria{};
    memoria.dwLength = sizeof(memoria);
    if (GlobalMemoryStatusEx(&memoria)) {
        stats.ramTotal = memoria.ullTotalPhys / (1024 * 1024);
        stats.ramUsed = (memoria.ullTotalPhys - memoria.ullAvailPhys) / (1024 * 1024);
    }

    FILE* sensores = _popen(
        "powershell -NoProfile -ExecutionPolicy Bypass -Command \"$s=Get-CimInstance -Namespace root/LibreHardwareMonitor -ClassName Sensor -ErrorAction SilentlyContinue; if(-not $s){$s=Get-CimInstance -Namespace root/OpenHardwareMonitor -ClassName Sensor -ErrorAction SilentlyContinue}; $t=$s|Where-Object {$_.SensorType -eq 'Temperature' -and $_.Name -match 'Package|Tctl|CPU'}|Select-Object -First 1; $p=$s|Where-Object {$_.SensorType -eq 'Power' -and $_.Name -match 'Package|PPT|CPU'}|Select-Object -First 1; Write-Output ($t.Value.ToString()+','+$p.Value.ToString())\"",
        "r");
    if (sensores) {
        char buffer[128] = {};
        if (fgets(buffer, sizeof(buffer), sensores)) {
            std::stringstream valores(buffer);
            std::string temperatura;
            std::string potencia;
            if (std::getline(valores, temperatura, ',') && std::getline(valores, potencia, ',')) {
                try {
                    stats.cpuTemperature = std::stod(Recortar(temperatura));
                    stats.cpuPower = std::stod(Recortar(potencia));
                } catch (...) {
                    stats.cpuTemperature = -1.0;
                    stats.cpuPower = -1.0;
                }
            }
        }
        _pclose(sensores);
    }
    return stats;
}

std::string ObtenerRutaExecutable() {
    char buffer[MAX_PATH] = {};
    DWORD longitud = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
    if (longitud == 0 || longitud >= MAX_PATH) {
        char cwd[MAX_PATH] = {};
        if (GetCurrentDirectoryA(MAX_PATH, cwd)) {
            return std::string(cwd);
        }
        return ".";
    }

    std::string ruta = buffer;
    const size_t ultimaBarra = ruta.find_last_of("\\/");
    if (ultimaBarra != std::string::npos) {
        return ruta.substr(0, ultimaBarra);
    }
    return ".";
}

std::string ObtenerUnidadDelDisco(const std::string& ruta) {
    if (ruta.size() >= 2 && ruta[1] == ':') {
        return ruta.substr(0, 2);
    }
    return "Sin unidad detectada";
}

std::string ObtenerTimestampIso() {
    time_t ahora = time(nullptr);
    tm local{};
    localtime_s(&local, &ahora);

    char buffer[32] = {};
    strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S", &local);
    return std::string(buffer);
}

std::string ObtenerNombreLogSql() {
    time_t ahora = time(nullptr);
    tm local{};
    localtime_s(&local, &ahora);

    char buffer[64] = {};
    strftime(buffer, sizeof(buffer), "%Y-%m-%d_%H-%M-%S", &local);
    return std::string(buffer) + "_server.sql";
}

std::string EscaparSqlString(const std::string& value) {
    std::string salida;
    salida.reserve(value.size());
    for (char c : value) {
        switch (c) {
            case '\'': salida += "''"; break;
            case '\n': salida += "\\n"; break;
            case '\r': salida += "\\r"; break;
            case '\t': salida += "\\t"; break;
            default: salida += c; break;
        }
    }
    return salida;
}

std::string ObtenerArchivoSqlLog(const std::string& ruta) {
    static std::string archivoSqlActual;
    if (!archivoSqlActual.empty()) {
        return archivoSqlActual;
    }

    const std::string directorioLogs = ruta + "\\logs";
    if (!CreateDirectoryA(directorioLogs.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        std::cerr << "No se pudo crear la carpeta de logs: " << directorioLogs << std::endl;
        return "";
    }

    archivoSqlActual = directorioLogs + "\\" + ObtenerNombreLogSql();
    std::ofstream cabecera(archivoSqlActual, std::ios::app);
    if (!cabecera.is_open()) {
        std::cerr << "No se pudo abrir el archivo de log: " << archivoSqlActual << std::endl;
        archivoSqlActual.clear();
        return "";
    }
    cabecera << "CREATE TABLE IF NOT EXISTS server_events ("
             << "id INTEGER PRIMARY KEY AUTOINCREMENT,"
             << "timestamp TEXT NOT NULL,"
             << "event TEXT NOT NULL,"
             << "status TEXT NOT NULL,"
             << "detail TEXT NOT NULL,"
             << "path TEXT NOT NULL,"
             << "disk TEXT NOT NULL"
             << ");\n";
    cabecera << "CREATE TABLE IF NOT EXISTS llama_usage ("
             << "id INTEGER PRIMARY KEY AUTOINCREMENT,"
             << "timestamp TEXT NOT NULL,"
             << "prompt_tokens INTEGER,"
             << "completion_tokens INTEGER,"
             << "total_tokens INTEGER,"
             << "session_total_tokens INTEGER NOT NULL,"
             << "request_max_tokens INTEGER NOT NULL,"
             << "server_n INTEGER,"
             << "gpu_available INTEGER NOT NULL,"
             << "gpu_name TEXT,"
             << "gpu_temperature_c INTEGER,"
             << "gpu_utilization_pct INTEGER,"
             << "vram_used_mib INTEGER,"
             << "vram_total_mib INTEGER,"
             << "vram_utilization_pct INTEGER,"
             << "gpu_power_draw_w REAL,"
             << "gpu_power_limit_w REAL,"
             << "gpu_power_utilization_pct INTEGER,"
             << "gpu_fan_speed_pct INTEGER"
             << ");\n";
    if (!cabecera.good()) {
        std::cerr << "No se pudo escribir la cabecera del log: " << archivoSqlActual << std::endl;
        archivoSqlActual.clear();
        return "";
    }
    return archivoSqlActual;
}

void GuardarEventoServidor(const std::string& evento, const std::string& estado, const std::string& detalle, const std::string& ruta) {
    const std::string archivoSqlActual = ObtenerArchivoSqlLog(ruta);
    if (archivoSqlActual.empty()) {
        return;
    }

    const std::string unidad = ObtenerUnidadDelDisco(ruta);
    const std::string sql = "INSERT INTO server_events (timestamp, event, status, detail, path, disk) VALUES ('" +
        ObtenerTimestampIso() + "', '" + EscaparSqlString(evento) + "', '" + EscaparSqlString(estado) + "', '" + EscaparSqlString(detalle) + "', '" + EscaparSqlString(ruta) + "', '" + EscaparSqlString(unidad) + "');\n";

    std::ofstream salida(archivoSqlActual, std::ios::app);
    if (!salida.is_open()) {
        std::cerr << "No se pudo abrir el archivo de log: " << archivoSqlActual << std::endl;
        return;
    }
    salida << sql;
    if (!salida.good()) {
        std::cerr << "No se pudo escribir en el archivo de log: " << archivoSqlActual << std::endl;
    }
}

std::string Barra(int porcentaje, int ancho = 32) {
    porcentaje = (std::max)(0, (std::min)(100, porcentaje));
    const int llenos = porcentaje * ancho / 100;
    return "[" + std::string(llenos, '#') + std::string(ancho - llenos, '.') + "]";
}

void MostrarMonitorGpu(const GpuStats& stats) {
    const int memoria = stats.memoryTotal > 0 ? stats.memoryUsed * 100 / stats.memoryTotal : 0;
    const int potencia = stats.powerLimit > 0 ? static_cast<int>(stats.powerDraw * 100 / stats.powerLimit) : 0;

    std::cout << "\x1b[2J\x1b[H";
    std::cout << "=== MONITOR GPU ===\n";
    std::cout << stats.name << "\n\n";
    std::cout << "Temperatura : " << std::setw(3) << stats.temperature << " C\n";
    std::cout << "Uso GPU     : " << std::setw(3) << stats.utilization << "% " << Barra(stats.utilization) << "\n";
    std::cout << "Memoria     : " << stats.memoryUsed << " / " << stats.memoryTotal << " MiB " << Barra(memoria) << "\n";
    std::cout << "Potencia    : " << std::fixed << std::setprecision(1) << stats.powerDraw << " / " << stats.powerLimit << " W " << Barra(potencia) << "\n";
    std::cout << "Ventilador  : " << stats.fanSpeed << "%\n";
    std::cout << "\nActualizando cada segundo...\n";
    std::cout.flush();
}

void MonitorGpu(std::atomic<bool>& activo) {
    while (activo) {
        GpuStats stats;
        if (ConsultarGpu(stats)) {
            MostrarMonitorGpu(stats);
        } else {
            std::cout << "\x1b[2J\x1b[H=== MONITOR GPU ===\nNo se pudieron leer las metricas de NVIDIA.\n";
            std::cout.flush();
        }
        for (int decima = 0; decima < 10 && activo; ++decima) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}


std::string EscaparJson(const std::string& value) {
    std::string result;
    for (const char character : value) {
        switch (character) {
        case '\\': result += "\\\\"; break;
        case '"': result += "\\\""; break;
        case '\n': result += "\\n"; break;
        case '\r': result += "\\r"; break;
        case '\t': result += "\\t"; break;
        default: result += character; break;
        }
    }
    return result;
}

std::string NombreArchivoSeguro(const std::string& nombre) {
    std::string resultado;
    for (const char character : nombre) {
        if (std::isalnum(static_cast<unsigned char>(character)) || character == '.' || character == '-' || character == '_') {
            resultado += character;
        } else {
            resultado += '_';
        }
    }
    while (!resultado.empty() && resultado.front() == '.') {
        resultado.erase(resultado.begin());
    }
    return resultado.empty() ? "github_download.bin" : resultado;
}

bool HostGithubPermitido(const std::string& host) {
    return host == "github.com" || host == "www.github.com" || host == "raw.githubusercontent.com" || host == "api.github.com";
}

std::string CodificarConsultaGithub(const std::string& consulta) {
    std::string resultado;
    for (const unsigned char character : consulta) {
        if (std::isalnum(character) || character == '-' || character == '_' || character == '.') {
            resultado += static_cast<char>(character);
        } else if (character == ' ') {
            resultado += '+';
        } else {
            const char hex[] = "0123456789ABCDEF";
            resultado += '%';
            resultado += hex[(character >> 4) & 0x0F];
            resultado += hex[character & 0x0F];
        }
    }
    return resultado;
}

bool BuscarRepositoriosGithub(const std::string& consulta, std::string& resultados, std::string& error) {
    const std::wstring host = L"api.github.com";
    const std::string ruta = "/search/repositories?q=" + CodificarConsultaGithub(consulta) + "&sort=stars&order=desc&per_page=5";
    const std::wstring rutaWide(ruta.begin(), ruta.end());
    HINTERNET sesion = WinHttpOpen(L"LingClient/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!sesion) {
        error = "WinHttpOpen no pudo inicializarse.";
        return false;
    }
    HINTERNET conexion = WinHttpConnect(sesion, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET solicitud = conexion ? WinHttpOpenRequest(conexion, L"GET", rutaWide.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    bool correcto = false;
    if (solicitud) {
        const wchar_t* encabezados = L"User-Agent: LingClient/1.0\r\nAccept: application/vnd.github+json\r\n";
        if (WinHttpSendRequest(solicitud, encabezados, static_cast<DWORD>(-1L), nullptr, 0, 0, 0) && WinHttpReceiveResponse(solicitud, nullptr)) {
            DWORD estado = 0;
            DWORD tamanoEstado = sizeof(estado);
            if (WinHttpQueryHeaders(solicitud, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &estado, &tamanoEstado, WINHTTP_NO_HEADER_INDEX) && estado >= 200 && estado < 300) {
                DWORD disponible = 0;
                std::array<char, 8192> buffer{};
                while (WinHttpQueryDataAvailable(solicitud, &disponible) && disponible > 0) {
                    DWORD leido = 0;
                    const DWORD porLeer = (std::min)(disponible, static_cast<DWORD>(buffer.size()));
                    if (!WinHttpReadData(solicitud, buffer.data(), porLeer, &leido) || leido == 0) {
                        break;
                    }
                    resultados.append(buffer.data(), leido);
                    if (resultados.size() > 2u * 1024u * 1024u) {
                        error = "La respuesta de GitHub es demasiado grande.";
                        resultados.clear();
                        break;
                    }
                }
                correcto = !resultados.empty() && error.empty();
            } else {
                error = "La busqueda de GitHub devolvio HTTP " + std::to_string(estado) + ".";
            }
        } else {
            error = "No se pudo consultar la API de busqueda de GitHub.";
        }
    } else {
        error = "No se pudo abrir la solicitud HTTPS a GitHub.";
    }
    if (solicitud) WinHttpCloseHandle(solicitud);
    if (conexion) WinHttpCloseHandle(conexion);
    WinHttpCloseHandle(sesion);
    return correcto;
}

bool DescargarDesdeGithub(const std::string& url, const std::string& nombreSolicitado, const std::string& rutaBase, std::string& rutaGuardada, std::string& error) {
    const std::string prefijo = "https://";
    if (url.rfind(prefijo, 0) != 0) {
        error = "La URL debe empezar por https://";
        return false;
    }

    const size_t inicioHost = prefijo.size();
    const size_t finHost = url.find('/', inicioHost);
    const std::string host = url.substr(inicioHost, finHost == std::string::npos ? std::string::npos : finHost - inicioHost);
    if (!HostGithubPermitido(host)) {
        error = "Solo se permiten URLs de GitHub.";
        return false;
    }

    std::string ruta = finHost == std::string::npos ? "/" : url.substr(finHost);
    const size_t finNombre = ruta.find_first_of("?#");
    const std::string rutaSinConsulta = ruta.substr(0, finNombre);
    std::string nombre = nombreSolicitado;
    if (nombre.empty()) {
        const size_t ultimaBarra = rutaSinConsulta.find_last_of('/');
        nombre = ultimaBarra == std::string::npos ? "github_download.bin" : rutaSinConsulta.substr(ultimaBarra + 1);
    }
    nombre = NombreArchivoSeguro(nombre);

    const std::filesystem::path directorioArchivos = std::filesystem::path(rutaBase) / "files";
    std::error_code errorFilesystem;
    std::filesystem::create_directories(directorioArchivos, errorFilesystem);
    if (errorFilesystem) {
        error = "No se pudo crear la carpeta files: " + errorFilesystem.message();
        return false;
    }
    const std::filesystem::path destino = directorioArchivos / nombre;
    const std::wstring hostWide(host.begin(), host.end());
    const std::wstring rutaWide(ruta.begin(), ruta.end());

    HINTERNET sesion = WinHttpOpen(L"LingClient/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!sesion) {
        error = "WinHttpOpen no pudo inicializarse.";
        return false;
    }
    HINTERNET conexion = WinHttpConnect(sesion, hostWide.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET solicitud = conexion ? WinHttpOpenRequest(conexion, L"GET", rutaWide.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    bool correcto = false;
    if (solicitud) {
        const wchar_t* encabezados = L"User-Agent: LingClient/1.0\r\nAccept: application/octet-stream\r\n";
        if (WinHttpSendRequest(solicitud, encabezados, static_cast<DWORD>(-1L), nullptr, 0, 0, 0) && WinHttpReceiveResponse(solicitud, nullptr)) {
            DWORD estado = 0;
            DWORD tamanoEstado = sizeof(estado);
            if (WinHttpQueryHeaders(solicitud, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &estado, &tamanoEstado, WINHTTP_NO_HEADER_INDEX) && estado >= 200 && estado < 300) {
                std::ofstream salida(destino, std::ios::binary | std::ios::trunc);
                DWORD disponible = 0;
                std::array<char, 8192> buffer{};
                size_t total = 0;
                while (salida.is_open() && WinHttpQueryDataAvailable(solicitud, &disponible) && disponible > 0) {
                    DWORD leido = 0;
                    const DWORD porLeer = (std::min)(disponible, static_cast<DWORD>(buffer.size()));
                    if (!WinHttpReadData(solicitud, buffer.data(), porLeer, &leido) || leido == 0) {
                        break;
                    }
                    total += leido;
                    if (total > 50u * 1024u * 1024u) {
                        salida.close();
                        DeleteFileA(destino.string().c_str());
                        error = "El archivo supera el limite de 50 MiB.";
                        break;
                    }
                    salida.write(buffer.data(), leido);
                }
                if (salida.is_open()) {
                    correcto = salida.good();
                    salida.close();
                }
                if (!correcto && error.empty()) {
                    DeleteFileA(destino.string().c_str());
                    error = "No se pudo guardar el contenido descargado.";
                }
                if (correcto) {
                    rutaGuardada = destino.string();
                }
            } else {
                error = "GitHub devolvio HTTP " + std::to_string(estado) + ".";
            }
        } else {
            error = "No se pudo completar la descarga desde GitHub.";
        }
    } else {
        error = "No se pudo abrir la solicitud HTTPS.";
    }
    if (solicitud) WinHttpCloseHandle(solicitud);
    if (conexion) WinHttpCloseHandle(conexion);
    WinHttpCloseHandle(sesion);
    return correcto;
}

bool ClonarRepositorioGithub(const std::string& url, const std::string& nombreSolicitado, const std::string& rutaBase, std::string& rutaGuardada, std::string& error) {
    const std::string prefijo = "https://github.com/";
    if (url.rfind(prefijo, 0) != 0 || url.find_first_of("?#") != std::string::npos) {
        error = "Para clonar un repositorio se necesita una URL https://github.com/usuario/repositorio.";
        return false;
    }

    std::string rutaRepositorio = url.substr(prefijo.size());
    while (!rutaRepositorio.empty() && rutaRepositorio.back() == '/') {
        rutaRepositorio.pop_back();
    }
    if (rutaRepositorio.size() > 4 && rutaRepositorio.substr(rutaRepositorio.size() - 4) == ".git") {
        rutaRepositorio.resize(rutaRepositorio.size() - 4);
    }
    const size_t primeraBarra = rutaRepositorio.find('/');
    const size_t ultimaBarra = rutaRepositorio.rfind('/');
    if (primeraBarra == std::string::npos || primeraBarra != ultimaBarra || rutaRepositorio.find_first_of("\\ \t\r\n") != std::string::npos) {
        error = "La URL no parece apuntar a un repositorio de GitHub.";
        return false;
    }

    const std::string nombreRepositorio = NombreArchivoSeguro(nombreSolicitado.empty() ? rutaRepositorio.substr(primeraBarra + 1) : nombreSolicitado);
    const std::filesystem::path directorioArchivos = std::filesystem::path(rutaBase) / "files";
    std::error_code errorFilesystem;
    std::filesystem::create_directories(directorioArchivos, errorFilesystem);
    if (errorFilesystem) {
        error = "No se pudo crear la carpeta files: " + errorFilesystem.message();
        return false;
    }
    const std::filesystem::path destino = directorioArchivos / nombreRepositorio;
    if (std::filesystem::exists(destino)) {
        error = "Ya existe la carpeta del repositorio: " + destino.string();
        return false;
    }

    std::wstring ejecutableGit = L"git";
    if (GetFileAttributesW(L"C:\\Program Files\\Git\\cmd\\git.exe") != INVALID_FILE_ATTRIBUTES) {
        ejecutableGit = L"C:\\Program Files\\Git\\cmd\\git.exe";
    } else if (GetFileAttributesW(L"C:\\Program Files (x86)\\Git\\cmd\\git.exe") != INVALID_FILE_ATTRIBUTES) {
        ejecutableGit = L"C:\\Program Files (x86)\\Git\\cmd\\git.exe";
    }
    std::wstring comando = L"\"" + ejecutableGit + L"\" clone \"" + std::wstring(url.begin(), url.end()) + L"\" \"" + std::wstring(destino.wstring()) + L"\"";
    std::vector<wchar_t> comandoMutable(comando.begin(), comando.end());
    comandoMutable.push_back(L'\0');
    STARTUPINFOW inicio{};
    inicio.cb = sizeof(inicio);
    PROCESS_INFORMATION proceso{};
    if (!CreateProcessW(nullptr, comandoMutable.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &inicio, &proceso)) {
        error = "No se pudo iniciar git. Comprueba que Git este instalado y disponible en PATH.";
        return false;
    }
    WaitForSingleObject(proceso.hProcess, INFINITE);
    DWORD codigoSalida = 1;
    GetExitCodeProcess(proceso.hProcess, &codigoSalida);
    CloseHandle(proceso.hThread);
    CloseHandle(proceso.hProcess);
    if (codigoSalida != 0) {
        std::filesystem::remove_all(destino, errorFilesystem);
        error = "git clone termino con codigo " + std::to_string(codigoSalida) + ".";
        return false;
    }
    rutaGuardada = destino.string();
    return true;
}

void ProcesarComandoGithub(const std::string& comando, const std::string& rutaBase) {
    const std::string argumentos = Recortar(comando.substr(7));
    const size_t separador = argumentos.find_first_of(" \t");
    const std::string url = argumentos.substr(0, separador);
    const std::string nombre = separador == std::string::npos ? "" : Recortar(argumentos.substr(separador + 1));
    if (url.empty()) {
        std::cout << "Uso: /github https://github.com/usuario/repositorio/archivo [nombre-opcional]" << std::endl;
        return;
    }

    std::string rutaGuardada;
    std::string error;
    const std::string prefijoGithub = "https://github.com/";
    std::string rutaGithub = url.rfind(prefijoGithub, 0) == 0 ? url.substr(prefijoGithub.size()) : "";
    while (!rutaGithub.empty() && rutaGithub.back() == '/') {
        rutaGithub.pop_back();
    }
    const bool esRepositorio = !rutaGithub.empty() && rutaGithub.find('/') != std::string::npos && rutaGithub.find('/') == rutaGithub.rfind('/') && url.find_first_of("?#") == std::string::npos;
    std::cout << (esRepositorio ? "Clonando repositorio completo desde GitHub..." : "Descargando desde GitHub...") << std::endl;
    const bool correcto = esRepositorio
        ? ClonarRepositorioGithub(url, nombre, rutaBase, rutaGuardada, error)
        : DescargarDesdeGithub(url, nombre, rutaBase, rutaGuardada, error);
    if (correcto) {
        std::cout << (esRepositorio ? "Repositorio guardado en: " : "Archivo guardado en: ") << rutaGuardada << std::endl;
        GuardarEventoServidor(esRepositorio ? "github_repository_clone" : "github_download", "ok", url, rutaGuardada);
    } else {
        std::cerr << "Descarga no realizada: " << error << std::endl;
        GuardarEventoServidor("github_download", "error", url + " | " + error, rutaBase + "\\files");
    }
}

void ConsultarLingModel(const std::string& prompt, const std::string& rutaBase);

void EjecutarOrdenGithubDelModelo(const std::string& respuesta, const std::string& rutaBase) {
    const std::string inicioBusqueda = "[GITHUB_SEARCH=";
    const size_t inicio = respuesta.find(inicioBusqueda);
    if (inicio != std::string::npos) {
        const size_t inicioConsulta = inicio + inicioBusqueda.size();
        const size_t fin = respuesta.find(']', inicioConsulta);
        if (fin == std::string::npos) {
            return;
        }
        const std::string consulta = Recortar(respuesta.substr(inicioConsulta, fin - inicioConsulta));
        std::string resultados;
        std::string error;
        if (!BuscarRepositoriosGithub(consulta, resultados, error)) {
            std::cerr << "No se pudo buscar en GitHub: " << error << std::endl;
            return;
        }
        std::cout << "Se encontraron repositorios candidatos. El modelo los esta comparando..." << std::endl;
        ConsultarLingModel(
            "RESULTADOS_DE_BUSQUEDA_GITHUB para la necesidad del usuario: " + consulta +
            "\nSelecciona el repositorio publico mas adecuado y responde exactamente con "
            "[GITHUB_RECOMMENDATION=https://github.com/usuario/repositorio|motivo breve]. "
            "Estos son los resultados JSON:\n" + resultados,
            rutaBase);
        return;
    }

    const std::string inicioOrden = "[GITHUB_RECOMMENDATION=";
    const size_t inicioRecomendacion = respuesta.find(inicioOrden);
    const size_t inicioLegacy = respuesta.find("[GITHUB_REPOSITORY=");
    const size_t inicioOrdenFinal = inicioRecomendacion != std::string::npos ? inicioRecomendacion : inicioLegacy;
    const std::string prefijoOrden = inicioRecomendacion != std::string::npos ? inicioOrden : "[GITHUB_REPOSITORY=";
    if (inicioOrdenFinal == std::string::npos) {
        return;
    }
    const size_t inicioUrl = inicioOrdenFinal + prefijoOrden.size();
    const size_t fin = respuesta.find(']', inicioUrl);
    if (fin == std::string::npos) {
        return;
    }

    const std::string recomendacion = respuesta.substr(inicioUrl, fin - inicioUrl);
    const size_t separador = recomendacion.find('|');
    const std::string url = Recortar(recomendacion.substr(0, separador));
    const std::string motivo = separador == std::string::npos ? "El modelo lo considera el candidato mas adecuado." : Recortar(recomendacion.substr(separador + 1));
    if (url.rfind("https://github.com/", 0) != 0) {
        std::cerr << "La orden del modelo no contiene una URL valida de GitHub." << std::endl;
        return;
    }

    std::cout << "\nRecomendacion de GitHub: " << url << std::endl;
    std::cout << "Motivo: " << motivo << std::endl;
    std::cout << "Quieres descargar este repositorio completo? (s/n): ";
    std::string confirmacion;
    if (!std::getline(std::cin, confirmacion) || (confirmacion != "s" && confirmacion != "S" && confirmacion != "si" && confirmacion != "SI")) {
        std::cout << "Descarga cancelada." << std::endl;
        return;
    }

    std::string rutaGuardada;
    std::string error;
    if (ClonarRepositorioGithub(url, "", rutaBase, rutaGuardada, error)) {
        std::cout << "Repositorio guardado en: " << rutaGuardada << std::endl;
        GuardarEventoServidor("github_repository_clone", "ok", url, rutaGuardada);
    } else {
        std::cerr << "No se pudo descargar el repositorio: " << error << std::endl;
        GuardarEventoServidor("github_repository_clone", "error", url + " | " + error, rutaBase + "\\files");
    }
}

int MaxTokensConfigurados() {
    const char* valor = std::getenv("LLAMA_MAX_TOKENS");
    if (!valor) {
        return 768;
    }
    try {
        return (std::max)(128, std::stoi(valor));
    } catch (...) {
        return 768;
    }
}

long long LeerConfiguracionNumerica(const char* nombre) {
    const char* valor = std::getenv(nombre);
    if (!valor || !*valor) {
        return -1;
    }
    char* fin = nullptr;
    const long long numero = std::strtoll(valor, &fin, 10);
    return fin != valor && *fin == '\0' && numero >= 0 ? numero : -1;
}

bool LeerCampoJsonNumerico(const std::string& objeto, const std::string& campo, long long& valor) {
    const std::string clave = "\"" + campo + "\"";
    size_t posicion = objeto.find(clave);
    if (posicion == std::string::npos) {
        return false;
    }
    posicion = objeto.find(':', posicion + clave.size());
    if (posicion == std::string::npos) {
        return false;
    }
    ++posicion;
    while (posicion < objeto.size() && std::isspace(static_cast<unsigned char>(objeto[posicion]))) {
        ++posicion;
    }
    if (posicion == objeto.size() || !std::isdigit(static_cast<unsigned char>(objeto[posicion]))) {
        return false;
    }
    char* fin = nullptr;
    const long long numero = std::strtoll(objeto.c_str() + posicion, &fin, 10);
    if (fin == objeto.c_str() + posicion || numero < 0) {
        return false;
    }
    valor = numero;
    return true;
}

std::string ExtraerObjetoJson(const std::string& json, const std::string& clave) {
    const size_t posicionClave = json.rfind("\"" + clave + "\"");
    const size_t inicio = posicionClave == std::string::npos ? std::string::npos : json.find('{', posicionClave);
    if (inicio == std::string::npos) {
        return "";
    }

    size_t profundidad = 0;
    bool dentroCadena = false;
    bool escape = false;
    for (size_t posicion = inicio; posicion < json.size(); ++posicion) {
        const char caracter = json[posicion];
        if (dentroCadena) {
            if (escape) {
                escape = false;
            } else if (caracter == '\\') {
                escape = true;
            } else if (caracter == '"') {
                dentroCadena = false;
            }
            continue;
        }
        if (caracter == '"') {
            dentroCadena = true;
        } else if (caracter == '{') {
            ++profundidad;
        } else if (caracter == '}' && --profundidad == 0) {
            return json.substr(inicio, posicion - inicio + 1);
        }
    }
    return "";
}

std::string SqlNullableInteger(long long valor) {
    return valor < 0 ? "NULL" : std::to_string(valor);
}

std::string SqlNullableReal(double valor, bool disponible) {
    if (!disponible) {
        return "NULL";
    }
    std::ostringstream resultado;
    resultado << std::fixed << std::setprecision(2) << valor;
    return resultado.str();
}

void GuardarUsoModelo(const std::string& respuesta, const std::string& ruta) {
    static long long tokensAcumulados = 0;
    long long tokensPrompt = -1;
    long long tokensGenerados = -1;
    long long tokensTotales = -1;

    const std::string objetoUso = ExtraerObjetoJson(respuesta, "usage");
    if (!objetoUso.empty()) {
        LeerCampoJsonNumerico(objetoUso, "prompt_tokens", tokensPrompt);
        LeerCampoJsonNumerico(objetoUso, "completion_tokens", tokensGenerados);
        LeerCampoJsonNumerico(objetoUso, "total_tokens", tokensTotales);
    }
    if (tokensTotales < 0 && tokensPrompt >= 0 && tokensGenerados >= 0) {
        tokensTotales = tokensPrompt + tokensGenerados;
    }
    if (tokensTotales >= 0) {
        tokensAcumulados += tokensTotales;
    }

    GpuStats gpu;
    const bool gpuDisponible = ConsultarGpu(gpu);
    const int vramUso = gpuDisponible && gpu.memoryTotal > 0 ? gpu.memoryUsed * 100 / gpu.memoryTotal : -1;
    const int potenciaUso = gpuDisponible && gpu.powerLimit > 0 ? static_cast<int>(gpu.powerDraw * 100 / gpu.powerLimit) : -1;
    const long long maxTokens = MaxTokensConfigurados();
    const long long limiteServidor = LeerConfiguracionNumerica("LLAMA_N");
    const std::string archivoSqlActual = ObtenerArchivoSqlLog(ruta);
    if (archivoSqlActual.empty()) {
        return;
    }

    const std::string sql =
        "INSERT INTO llama_usage (timestamp, prompt_tokens, completion_tokens, total_tokens, session_total_tokens, request_max_tokens, server_n, gpu_available, gpu_name, gpu_temperature_c, gpu_utilization_pct, vram_used_mib, vram_total_mib, vram_utilization_pct, gpu_power_draw_w, gpu_power_limit_w, gpu_power_utilization_pct, gpu_fan_speed_pct) VALUES ('" +
        ObtenerTimestampIso() + "', " +
        SqlNullableInteger(tokensPrompt) + ", " +
        SqlNullableInteger(tokensGenerados) + ", " +
        SqlNullableInteger(tokensTotales) + ", " +
        std::to_string(tokensAcumulados) + ", " +
        std::to_string(maxTokens) + ", " +
        SqlNullableInteger(limiteServidor) + ", " +
        (gpuDisponible ? "1" : "0") + ", " +
        (gpuDisponible ? "'" + EscaparSqlString(gpu.name) + "'" : "NULL") + ", " +
        SqlNullableInteger(gpuDisponible ? gpu.temperature : -1) + ", " +
        SqlNullableInteger(gpuDisponible ? gpu.utilization : -1) + ", " +
        SqlNullableInteger(gpuDisponible ? gpu.memoryUsed : -1) + ", " +
        SqlNullableInteger(gpuDisponible ? gpu.memoryTotal : -1) + ", " +
        SqlNullableInteger(vramUso) + ", " +
        SqlNullableReal(gpu.powerDraw, gpuDisponible) + ", " +
        SqlNullableReal(gpu.powerLimit, gpuDisponible) + ", " +
        SqlNullableInteger(potenciaUso) + ", " +
        SqlNullableInteger(gpuDisponible ? gpu.fanSpeed : -1) +
        ");\n";

    std::ofstream salida(archivoSqlActual, std::ios::app);
    if (!salida.is_open()) {
        std::cerr << "No se pudo abrir el archivo de uso del modelo: " << archivoSqlActual << std::endl;
        return;
    }
    salida << sql;
    if (!salida.good()) {
        std::cerr << "No se pudo guardar el uso del modelo en: " << archivoSqlActual << std::endl;
    }
}

std::string CrearJsonGpu() {
    GpuStats stats;
    const SystemStats sistema = ConsultarSistema();
    if (!ConsultarGpu(stats)) {
        return "{\"ok\":false,\"cpuUsage\":" + std::to_string(sistema.cpuUsage) + ",\"ramUsed\":" + std::to_string(sistema.ramUsed) + ",\"ramTotal\":" + std::to_string(sistema.ramTotal) + ",\"cpuTemperature\":" + std::to_string(sistema.cpuTemperature) + ",\"cpuPower\":" + std::to_string(sistema.cpuPower) + "}";
    }

    std::ostringstream json;
    json << std::fixed << std::setprecision(1)
         << "{\"ok\":true,\"name\":\"" << EscaparJson(stats.name)
         << "\",\"temperature\":" << stats.temperature
         << ",\"utilization\":" << stats.utilization
         << ",\"memoryUsed\":" << stats.memoryUsed
         << ",\"memoryTotal\":" << stats.memoryTotal
         << ",\"powerDraw\":" << stats.powerDraw
         << ",\"powerLimit\":" << stats.powerLimit
         << ",\"fanSpeed\":" << stats.fanSpeed
         << ",\"cpuUsage\":" << sistema.cpuUsage
         << ",\"ramUsed\":" << sistema.ramUsed
         << ",\"ramTotal\":" << sistema.ramTotal
         << ",\"cpuTemperature\":" << sistema.cpuTemperature
         << ",\"cpuPower\":" << sistema.cpuPower << "}";
    return json.str();
}

const char* PanelHtml() {
    return R"HTML(<!doctype html>
<html lang="es">
<head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Monitor GPU local</title>
<style>
:root{color-scheme:dark;font-family:Segoe UI,Arial,sans-serif;background:#101419;color:#e8edf2}
body{max-width:1000px;margin:0 auto;padding:28px;background:#101419}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:14px}
.card{background:#18212b;border:1px solid #2c3c4b;border-radius:8px;padding:18px}
.label{color:#93a4b5;font-size:13px;text-transform:uppercase;letter-spacing:.08em}.value{font-size:30px;font-weight:700;margin:9px 0}
.bar{height:9px;background:#2c3c4b;border-radius:3px;overflow:hidden}.fill{height:100%;background:#45c486;transition:width .35s}
canvas{width:100%;height:250px;background:#141c24;border:1px solid #2c3c4b;border-radius:8px;margin-top:14px}
#status{color:#45c486} @media(max-width:600px){body{padding:18px}.value{font-size:25px}}
</style></head>
<body><h1 id="gpu">Monitor GPU</h1><div class="sub">127.0.0.1:9090 · <span id="status">conectando...</span></div>
<div class="grid">
<div class="card"><div class="label">Temperatura</div><div class="value"><span id="temp">--</span> °C</div></div>
<div class="card"><div class="label">Uso GPU</div><div class="value"><span id="use">--</span> %</div><div class="bar"><div id="usebar" class="fill"></div></div></div>
<div class="card"><div class="label">Memoria VRAM</div><div class="value"><span id="mem">--</span> MiB</div><div class="bar"><div id="membar" class="fill"></div></div></div>
<div class="card"><div class="label">Potencia</div><div class="value"><span id="power">--</span> W</div><div class="bar"><div id="powerbar" class="fill"></div></div></div>
<div class="card"><div class="label">Ventilador</div><div class="value"><span id="fan">--</span> %</div></div>
<div class="card"><div class="label">Uso CPU</div><div class="value"><span id="cpu">--</span> %</div><div class="bar"><div id="cpubar" class="fill"></div></div></div>
<div class="card"><div class="label">Memoria RAM</div><div class="value"><span id="ram">--</span> MiB</div><div class="bar"><div id="rambar" class="fill"></div></div></div>
<div class="card"><div class="label">Temperatura CPU</div><div class="value"><span id="cputemp">--</span> °C</div></div>
<div class="card"><div class="label">Consumo CPU</div><div class="value"><span id="cpupower">--</span> W</div></div>
</div><canvas id="chart" width="960" height="250"></canvas>
<script>
const history=[]; const canvas=document.getElementById('chart'),ctx=canvas.getContext('2d');
function draw(){ctx.clearRect(0,0,canvas.width,canvas.height);ctx.strokeStyle='#2c3c4b';ctx.lineWidth=1;
 for(let y=0;y<5;y++){let py=20+y*50;ctx.beginPath();ctx.moveTo(45,py);ctx.lineTo(940,py);ctx.stroke();ctx.fillStyle='#93a4b5';ctx.fillText((100-y*25)+'%',8,py+4)}
 if(history.length<2)return;ctx.strokeStyle='#45c486';ctx.lineWidth=3;ctx.beginPath();history.forEach((v,i)=>{let x=45+i*895/59,y=220-v*2; i?ctx.lineTo(x,y):ctx.moveTo(x,y)});ctx.stroke()}
async function update(){try{let r=await fetch('/api/gpu');let d=await r.json();if(!d.ok)throw 0;
 gpu.textContent=d.name;temp.textContent=d.temperature;use.textContent=d.utilization;mem.textContent=d.memoryUsed+' / '+d.memoryTotal;power.textContent=d.powerDraw.toFixed(1)+' / '+d.powerLimit.toFixed(1);fan.textContent=d.fanSpeed;
 cpu.textContent=d.cpuUsage;ram.textContent=d.ramUsed+' / '+d.ramTotal;cputemp.textContent=d.cpuTemperature<0?'N/D':d.cpuTemperature.toFixed(1);cpupower.textContent=d.cpuPower<0?'N/D':d.cpuPower.toFixed(1);usebar.style.width=d.utilization+'%';membar.style.width=(d.memoryUsed/d.memoryTotal*100)+'%';powerbar.style.width=(d.powerDraw/d.powerLimit*100)+'%';cpubar.style.width=d.cpuUsage+'%';rambar.style.width=(d.ramUsed/d.ramTotal*100)+'%';
 history.push(d.utilization);if(history.length>60)history.shift();draw();status.textContent='actualizado '+new Date().toLocaleTimeString();
 }catch(e){status.textContent='sin conexión';status.style.color='#ef8f6d'}}setInterval(update,1000);update();
</script></body></html>)HTML";
}

void ServirPanelGpu(std::atomic<bool>& activo) {
    WSADATA winsockData{};
    if (WSAStartup(MAKEWORD(2, 2), &winsockData) != 0) {
        std::cerr << "No se pudo iniciar Winsock para el panel GPU." << std::endl;
        return;
    }

    SOCKET servidor = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (servidor == INVALID_SOCKET) {
        WSACleanup();
        return;
    }

    sockaddr_in direccion{};
    direccion.sin_family = AF_INET;
    direccion.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    direccion.sin_port = htons(PUERTO_PANEL_GPU);
    BOOL reutilizar = TRUE;
    setsockopt(servidor, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reutilizar), sizeof(reutilizar));
    if (bind(servidor, reinterpret_cast<sockaddr*>(&direccion), sizeof(direccion)) == SOCKET_ERROR || listen(servidor, 4) == SOCKET_ERROR) {
        closesocket(servidor);
        WSACleanup();
        return;
    }

    u_long noBloqueante = 1;
    ioctlsocket(servidor, FIONBIO, &noBloqueante);
    std::cout << "Panel GPU: http://127.0.0.1:" << PUERTO_PANEL_GPU << std::endl;

    while (activo) {
        SOCKET cliente = accept(servidor, nullptr, nullptr);
        if (cliente == INVALID_SOCKET) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        char solicitud[2048]{};
        const int recibidos = recv(cliente, solicitud, sizeof(solicitud) - 1, 0);
        const bool api = recibidos > 0 && std::string(solicitud, recibidos).find("GET /api/gpu") == 0;
        const std::string cuerpo = api ? CrearJsonGpu() : PanelHtml();
        const std::string tipo = api ? "application/json" : "text/html; charset=utf-8";
        const std::string respuesta = "HTTP/1.1 200 OK\r\nContent-Type: " + tipo + "\r\nContent-Length: " + std::to_string(cuerpo.size()) + "\r\nConnection: close\r\n\r\n" + cuerpo;
        send(cliente, respuesta.c_str(), static_cast<int>(respuesta.size()), 0);
        closesocket(cliente);
    }

    closesocket(servidor);
    WSACleanup();
}

void MostrarAdvertenciaMultiModelo() {
    std::cout << "\n============================================================\n";
    std::cout << "!!! CUIDADO CON LO QUE ESTAS POR HACER !!!\n";
    std::cout << "Vas a ejecutar los 4 modelos a la vez en esta maquina:\n";
    std::cout << "  - DeepSeek-R1-Distill-Qwen-32B-Q3_K_S\n";
    std::cout << "  - gemma-4-12B-it-Q8_0\n";
    std::cout << "  - Ling-3.0-tiny-Q8_0\n";
    std::cout << "  - NVIDIA-Nemotron-3.5-Lightning-30B-A3B-Q4_K_M\n";
    std::cout << "Esto puede consumir mucha VRAM, RAM y carga de CPU.\n";
    std::cout << "Asegurate de tener suficiente ventilacion y energia antes de continuar.\n";
    std::cout << "============================================================\n\n";
}

void ConsultarLingModel(const std::string& prompt, const std::string& rutaBase) {
    HINTERNET hSession = WinHttpOpen(L"LingClient/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        std::cerr << "Error: WinHttpOpen no pudo inicializarse." << std::endl;
        return;
    }

    const std::string llamaHost = HostLlama();
    const unsigned short llamaPort = PuertoLlama();
    const std::wstring llamaHostWide(llamaHost.begin(), llamaHost.end());
    HINTERNET hConnect = nullptr;
    for (int intento = 0; intento < 30 && !hConnect; ++intento) {
        hConnect = WinHttpConnect(hSession, llamaHostWide.c_str(), llamaPort, 0);
        if (!hConnect) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }
    if (!hConnect) {
        std::cerr << "Error: llama-server no estuvo disponible en " << llamaHost << ":" << llamaPort << " tras 30 segundos." << std::endl;
        WinHttpCloseHandle(hSession);
        return;
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"POST", L"/v1/chat/completions", NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!hRequest) {
        std::cerr << "Error: no se pudo crear la solicitud HTTP." << std::endl;
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return;
    }

    const std::string instruccionesSistema =
        "Eres un asistente local con una herramienta para repositorios publicos de GitHub. "
        "Si el usuario pide un repositorio y proporciona una URL concreta, recomienda ese repositorio con una sola orden exacta: "
        "[GITHUB_RECOMMENDATION=https://github.com/usuario/repositorio|motivo breve]. "
        "Si el usuario describe una necesidad pero no proporciona URL, solicita una busqueda con una sola orden exacta: "
        "[GITHUB_SEARCH=palabras clave]. No inventes URLs ni uses otros dominios. "
        "Cuando recibas RESULTADOS_DE_BUSQUEDA_GITHUB, elige el candidato publico mas adecuado y responde solo con "
        "[GITHUB_RECOMMENDATION=https://github.com/usuario/repositorio|motivo breve]. "
        "Nunca afirmes que descargaste un repositorio: el programa pedira confirmacion y lo descargara despues. "
        "Para cualquier otra solicitud, responde normalmente sin esas ordenes.";
    std::string jsonPayload = "{"
        "\"model\": \"Ling-3.0-tiny-Q8_0\","
        "\"messages\": [{\"role\": \"system\",\"content\": \"" + EscaparJson(instruccionesSistema) + "\"},"
        "{\"role\": \"user\",\"content\": \"" + EscaparJson(prompt) + "\"}],"
        "\"temperature\": 0.3,"
        "\"max_tokens\": " + std::to_string(MaxTokensConfigurados()) +
    "}";

    std::wstring headers = L"Content-Type: application/json\r\n";
    
    std::cout << "[Ling-3.0] Procesando tu solicitud en GPU..." << std::endl;

    if (WinHttpSendRequest(hRequest, headers.c_str(), -1, (LPVOID)jsonPayload.c_str(), (DWORD)jsonPayload.length(), (DWORD)jsonPayload.length(), 0)) {
        if (WinHttpReceiveResponse(hRequest, NULL)) {
            DWORD dwSize = 0;
            DWORD dwDownloaded = 0;
            std::string responseBuffer = "";
            
            do {
                if (!WinHttpQueryDataAvailable(hRequest, &dwSize)) {
                    std::cerr << "Error leyendo la respuesta del servidor." << std::endl;
                    break;
                }
                if (dwSize > 0) {
                    char* pszOutBuffer = new char[dwSize + 1];
                    ZeroMemory(pszOutBuffer, dwSize + 1);
                    if (WinHttpReadData(hRequest, (LPVOID)pszOutBuffer, dwSize, &dwDownloaded)) {
                        responseBuffer.append(pszOutBuffer, dwDownloaded);
                    }
                    delete[] pszOutBuffer;
                }
            } while (dwSize > 0);

            GuardarUsoModelo(responseBuffer, rutaBase);
            std::cout << "\n--- Respuesta Completa (JSON) ---" << std::endl;
            std::cout << responseBuffer << std::endl;
            EjecutarOrdenGithubDelModelo(responseBuffer, rutaBase);
        } else {
            std::cerr << "Error: el servidor no devolvio una respuesta." << std::endl;
        }
    } else {
        std::cerr << "Error: No se pudo conectar con el servidor llama.cpp. ¿Esta encendido?" << std::endl;
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
}

int main() {
    // Forzar la consola de Windows 11 a UTF-8 para evitar caracteres extraños en las tildes
    SetConsoleOutputCP(CP_UTF8);

    HANDLE consola = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD modo = 0;
    if (consola != INVALID_HANDLE_VALUE && GetConsoleMode(consola, &modo)) {
        SetConsoleMode(consola, modo | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }

    const std::string rutaEjecutable = ObtenerRutaExecutable();
    const std::string unidadDisco = ObtenerUnidadDelDisco(rutaEjecutable);
    SetCurrentDirectoryA(rutaEjecutable.c_str());

    GuardarEventoServidor("startup", "ok", "Programa arrancado", rutaEjecutable);

    std::cout << "========================================" << std::endl;
    std::cout << "Ruta del programa detectada: " << rutaEjecutable << std::endl;
    std::cout << "Unidad de disco detectada: " << unidadDisco << std::endl;
    std::cout << "========================================" << std::endl << std::endl;

    MostrarAdvertenciaMultiModelo();

    std::atomic<bool> panelActivo(true);
    std::thread panel(ServirPanelGpu, std::ref(panelActivo));
    
    std::string pregunta = "Explica brevemente que es un algoritmo en programacion.";
    ConsultarLingModel(pregunta, rutaEjecutable);

    std::cout << "\nEl panel sigue disponible en http://127.0.0.1:" << PUERTO_PANEL_GPU << std::endl;
    std::cout << "Escribe /bye para cerrar el servidor de IA y liberar RAM/VRAM." << std::endl;
    std::cout << "Para clonar un repositorio completo: /github https://github.com/usuario/repositorio [nombre-carpeta]" << std::endl;
    std::cout << "Escribe /reset para reiniciar llama-server conservando el modelo actual." << std::endl;
    std::string comando;
    bool reiniciarServidor = false;
    while (std::getline(std::cin, comando)) {
        const std::string comandoRecortado = Recortar(comando);
        if (comandoRecortado == "/bye") {
            break;
        }
        if (comandoRecortado == "/reset") {
            reiniciarServidor = true;
            break;
        }
        if (comandoRecortado == "/github" || comandoRecortado.rfind("/github ", 0) == 0) {
            ProcesarComandoGithub(comandoRecortado, rutaEjecutable);
            continue;
        }
        ConsultarLingModel(comandoRecortado, rutaEjecutable);
    }

    GuardarEventoServidor(reiniciarServidor ? "reset" : "shutdown", "ok", reiniciarServidor ? "Se solicito reiniciar llama-server" : "Se recibio /bye y se cierra el servidor", rutaEjecutable);

    panelActivo = false;
    panel.join();

    return reiniciarServidor ? 42 : 0;
}
