#define _WIN32_WINNT 0x0601
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "sqlite3.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(lib, "Ws2_32.lib")

namespace fs = std::filesystem;

struct Device {
    std::string id;
    std::string ip;
    std::string name;
    std::string platform = "Unknown";
    std::string status = "pending";
    std::string provisioning = "pending";
};

struct ScannedService {
    std::string port;
    std::string state;
    std::string protocol;
    std::string service;
    std::string version;
};

const fs::path databaseFile = fs::path("data") / "devices.sql";
const fs::path legacyDataFile = fs::path("data") / "devices.json";
const fs::path scansFile = fs::path("data") / "scans.sql";
const fs::path nmapExecutable = fs::path("tools") / "nmap" / "nmap.exe";
sqlite3* database = nullptr;
std::vector<Device> devices;

std::string trim(const std::string& value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    const auto last = value.find_last_not_of(" \t\r\n");
    return first == std::string::npos ? "" : value.substr(first, last - first + 1);
}

std::string jsonEscape(const std::string& value) {
    std::string escaped;
    for (const char character : value) {
        switch (character) {
            case '"': escaped += "\\\""; break;
            case '\\': escaped += "\\\\"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default: escaped += character; break;
        }
    }
    return escaped;
}

std::string currentTimestamp() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    std::ostringstream output;
    output << std::setfill('0') << std::setw(4) << now.wYear << '-'
           << std::setw(2) << now.wMonth << '-' << std::setw(2) << now.wDay << 'T'
           << std::setw(2) << now.wHour << ':' << std::setw(2) << now.wMinute << ':'
           << std::setw(2) << now.wSecond;
    return output.str();
}

bool validIpOrHostname(const std::string& value) {
    static const std::regex pattern(R"(^(([0-9]{1,3}\.){3}[0-9]{1,3}|[a-zA-Z0-9.-]+)$)");
    return std::regex_match(value, pattern);
}

bool validNetwork(const std::string& value) {
    static const std::regex pattern(R"(^(([0-9]{1,3}\.){3}[0-9]{1,3})/(3[0-2]|[12]?[0-9])$)");
    if (!std::regex_match(value, pattern)) return false;
    const auto slash = value.find('/');
    std::istringstream octets(value.substr(0, slash));
    std::string octet;
    while (std::getline(octets, octet, '.')) {
        if (std::stoi(octet) > 255) return false;
    }
    return true;
}

bool validPortSpec(const std::string& value) {
    static const std::regex pattern(R"(^[0-9,-]+$)");
    return !value.empty() && value.size() <= 256 && std::regex_match(value, pattern);
}

std::string queryValue(const std::string& route, const std::string& key) {
    const auto queryStart = route.find('?');
    if (queryStart == std::string::npos) return "";
    const std::string query = route.substr(queryStart + 1);
    const std::string marker = key + "=";
    const auto valueStart = query.find(marker);
    if (valueStart == std::string::npos) return "";
    const auto valueEnd = query.find('&', valueStart + marker.size());
    return query.substr(valueStart + marker.size(), valueEnd == std::string::npos ? std::string::npos : valueEnd - valueStart - marker.size());
}

std::string commandOutput(const std::string& command, int& exitCode) {
    FILE* process = _popen(command.c_str(), "r");
    if (!process) {
        exitCode = -1;
        return "";
    }
    std::string output;
    char buffer[1024] = {};
    while (fgets(buffer, sizeof(buffer), process)) output += buffer;
    exitCode = _pclose(process);
    return output;
}

std::string pingJson(const std::string& target) {
    if (!validIpOrHostname(target)) return R"({"error":"IP o hostname no válido"})";
    int exitCode = 0;
    const std::string output = commandOutput("ping -n 1 -w 1000 " + target + " 2>NUL", exitCode);
    const bool reachable = exitCode == 0;
    const auto timeStart = output.find("tiempo=");
    const auto englishTimeStart = output.find("time=");
    const auto markerStart = timeStart != std::string::npos ? timeStart + 7 : englishTimeStart == std::string::npos ? std::string::npos : englishTimeStart + 5;
    std::string latency;
    if (markerStart != std::string::npos) {
        const auto latencyEnd = output.find("ms", markerStart);
        if (latencyEnd != std::string::npos) latency = trim(output.substr(markerStart, latencyEnd - markerStart));
    }
    return "{\"target\":\"" + jsonEscape(target) + "\",\"reachable\":"
        + (reachable ? "true" : "false") + ",\"latencyMs\":"
        + (latency.empty() ? "null" : latency) + "}";
}

std::string networkDiagnosticsJson() {
    int adapterExitCode = 0;
    int routeExitCode = 0;
    const std::string adapters = commandOutput("ipconfig /all", adapterExitCode);
    const std::string routes = commandOutput("route print", routeExitCode);
    return "{\"adapters\":\"" + jsonEscape(adapters) + "\",\"routes\":\""
        + jsonEscape(routes) + "\",\"adapterCommandOk\":" + (adapterExitCode == 0 ? "true" : "false")
        + ",\"routeCommandOk\":" + (routeExitCode == 0 ? "true" : "false") + "}";
}

std::string jsonValue(const std::string& object, const std::string& key) {
    const std::string marker = "\"" + key + "\":\"";
    const auto start = object.find(marker);
    if (start == std::string::npos) return "";
    const auto valueStart = start + marker.size();
    const auto valueEnd = object.find('"', valueStart);
    return valueEnd == std::string::npos ? "" : object.substr(valueStart, valueEnd - valueStart);
}

std::vector<Device> readLegacyDevices() {
    std::ifstream file(legacyDataFile);
    std::vector<Device> legacyDevices;
    if (!file) return legacyDevices;
    std::stringstream contents;
    contents << file.rdbuf();
    const std::string text = contents.str();
    size_t cursor = 0;
    while ((cursor = text.find('{', cursor)) != std::string::npos) {
        const auto end = text.find('}', cursor);
        if (end == std::string::npos) break;
        const std::string object = text.substr(cursor, end - cursor + 1);
        Device device;
        device.id = jsonValue(object, "id");
        device.ip = jsonValue(object, "ip");
        device.name = jsonValue(object, "name");
        device.platform = jsonValue(object, "platform");
        device.status = jsonValue(object, "status");
        device.provisioning = jsonValue(object, "provisioning");
        if (!device.ip.empty()) legacyDevices.push_back(device);
        cursor = end + 1;
    }
    return legacyDevices;
}

bool executeSql(const std::string& sql) {
    char* error = nullptr;
    const int result = sqlite3_exec(database, sql.c_str(), nullptr, nullptr, &error);
    if (result != SQLITE_OK) {
        std::cerr << "Error SQLite: " << (error ? error : "desconocido") << "\n";
        sqlite3_free(error);
        return false;
    }
    return true;
}

bool insertDevice(const Device& device) {
    sqlite3_stmt* statement = nullptr;
    const char* sql = "INSERT OR IGNORE INTO devices (id, ip, name, platform, status, provisioning) VALUES (?, ?, ?, ?, ?, ?)";
    if (sqlite3_prepare_v2(database, sql, -1, &statement, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(statement, 1, device.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 2, device.ip.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 3, device.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 4, device.platform.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 5, device.status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 6, device.provisioning.c_str(), -1, SQLITE_TRANSIENT);
    const bool success = sqlite3_step(statement) == SQLITE_DONE;
    sqlite3_finalize(statement);
    return success;
}

std::string sqlEscape(const std::string& value) {
    std::string escaped;
    for (const char character : value) {
        if (character == '\'') escaped += '\'';
        escaped += character;
    }
    return escaped;
}

bool saveDatabaseSql() {
    std::ofstream file(databaseFile, std::ios::trunc);
    if (!file) return false;
    file << "CREATE TABLE IF NOT EXISTS devices (id TEXT PRIMARY KEY, ip TEXT NOT NULL UNIQUE, name TEXT NOT NULL, platform TEXT NOT NULL, status TEXT NOT NULL, provisioning TEXT NOT NULL);\n";
    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(database, "SELECT id, ip, name, platform, status, provisioning FROM devices ORDER BY rowid", -1, &statement, nullptr) != SQLITE_OK) return false;
    while (sqlite3_step(statement) == SQLITE_ROW) {
        file << "INSERT INTO devices (id, ip, name, platform, status, provisioning) VALUES ('"
             << sqlEscape(reinterpret_cast<const char*>(sqlite3_column_text(statement, 0))) << "', '"
             << sqlEscape(reinterpret_cast<const char*>(sqlite3_column_text(statement, 1))) << "', '"
             << sqlEscape(reinterpret_cast<const char*>(sqlite3_column_text(statement, 2))) << "', '"
             << sqlEscape(reinterpret_cast<const char*>(sqlite3_column_text(statement, 3))) << "', '"
             << sqlEscape(reinterpret_cast<const char*>(sqlite3_column_text(statement, 4))) << "', '"
             << sqlEscape(reinterpret_cast<const char*>(sqlite3_column_text(statement, 5))) << "');\n";
    }
    sqlite3_finalize(statement);
    return file.good();
}

bool initializeDatabase() {
    fs::create_directories(databaseFile.parent_path());
    if (sqlite3_open(":memory:", &database) != SQLITE_OK) return false;
    if (!executeSql("CREATE TABLE IF NOT EXISTS devices (id TEXT PRIMARY KEY, ip TEXT NOT NULL UNIQUE, name TEXT NOT NULL, platform TEXT NOT NULL, status TEXT NOT NULL, provisioning TEXT NOT NULL)")) return false;
    std::ifstream sqlFile(databaseFile);
    if (sqlFile) {
        std::stringstream contents;
        contents << sqlFile.rdbuf();
        if (!contents.str().empty() && !executeSql(contents.str())) return false;
    }
    sqlite3_stmt* countStatement = nullptr;
    sqlite3_prepare_v2(database, "SELECT COUNT(*) FROM devices", -1, &countStatement, nullptr);
    const bool empty = sqlite3_step(countStatement) == SQLITE_ROW && sqlite3_column_int(countStatement, 0) == 0;
    sqlite3_finalize(countStatement);
    if (empty) {
        for (const auto& device : readLegacyDevices()) insertDevice(device);
    }
    return saveDatabaseSql();
}

void loadDevices() {
    devices.clear();
    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(database, "SELECT id, ip, name, platform, status, provisioning FROM devices ORDER BY rowid", -1, &statement, nullptr) != SQLITE_OK) return;
    while (sqlite3_step(statement) == SQLITE_ROW) {
        devices.push_back({
            reinterpret_cast<const char*>(sqlite3_column_text(statement, 0)),
            reinterpret_cast<const char*>(sqlite3_column_text(statement, 1)),
            reinterpret_cast<const char*>(sqlite3_column_text(statement, 2)),
            reinterpret_cast<const char*>(sqlite3_column_text(statement, 3)),
            reinterpret_cast<const char*>(sqlite3_column_text(statement, 4)),
            reinterpret_cast<const char*>(sqlite3_column_text(statement, 5))
        });
    }
    sqlite3_finalize(statement);
}

std::string devicesJson() {
    std::ostringstream output;
    output << "[";
    for (size_t index = 0; index < devices.size(); ++index) {
        const auto& device = devices[index];
        output << "{\"id\":\"" << jsonEscape(device.id) << "\",\"ip\":\"" << jsonEscape(device.ip)
               << "\",\"name\":\"" << jsonEscape(device.name) << "\",\"platform\":\""
               << jsonEscape(device.platform) << "\",\"status\":\"" << device.status
               << "\",\"provisioning\":\"" << device.provisioning << "\"}";
        if (index + 1 < devices.size()) output << ',';
    }
    return output.str() + "]";
}

std::string scanNetworkJson(const std::string& network) {
    if (!validNetwork(network)) return R"({"error":"Red CIDR no válida"})";
    const std::string command = "\"" + nmapExecutable.string() + "\" -sn -n " + network + " -oG - 2>NUL";
    FILE* process = _popen(command.c_str(), "r");
    if (!process) return R"({"error":"No se pudo ejecutar Nmap"})";
    std::set<std::string> activeHosts;
    char buffer[512] = {};
    const std::regex hostPattern(R"(^Host: ([^ ]+).+Status: Up)");
    while (fgets(buffer, sizeof(buffer), process)) {
        std::smatch match;
        const std::string line(buffer);
        if (std::regex_search(line, match, hostPattern) && validIpOrHostname(match[1].str())) activeHosts.insert(match[1].str());
    }
    const int exitCode = _pclose(process);
    if (exitCode != 0 && activeHosts.empty()) return R"({"error":"Nmap no está instalado o no se pudo ejecutar"})";
    for (const auto& host : activeHosts) {
        const auto existing = std::find_if(devices.begin(), devices.end(), [&host](const Device& device) {
            return device.ip == host;
        });
        if (existing != devices.end()) continue;
        Device device{
            "device-" + std::to_string(devices.size() + 1),
            host,
            host
        };
        if (insertDevice(device)) devices.push_back(device);
    }
    if (!activeHosts.empty()) saveDatabaseSql();
    std::ostringstream output;
    output << "{\"network\":\"" << jsonEscape(network) << "\",\"hosts\":[";
    size_t index = 0;
    for (const auto& host : activeHosts) {
        if (index++ > 0) output << ',';
        output << "\"" << jsonEscape(host) << "\"";
    }
    output << "]}";
    return output.str();
}

std::string serviceJson(const ScannedService& service) {
    return "{\"port\":\"" + jsonEscape(service.port) + "\",\"state\":\""
        + jsonEscape(service.state) + "\",\"protocol\":\"" + jsonEscape(service.protocol)
        + "\",\"service\":\"" + jsonEscape(service.service) + "\",\"version\":\""
        + jsonEscape(service.version) + "\"}";
}

bool saveScanSql(const std::string& target, const std::vector<ScannedService>& services, std::string& error) {
    fs::create_directories(scansFile.parent_path());
    if (!fs::exists(scansFile)) {
        std::ofstream schema(scansFile);
        if (!schema) {
            error = "No se pudo crear data/scans.sql.";
            return false;
        }
        schema << "CREATE TABLE IF NOT EXISTS scans (id INTEGER PRIMARY KEY AUTOINCREMENT, ip TEXT NOT NULL, ports TEXT NOT NULL, scanned_at TEXT NOT NULL);\n";
    }
    std::ostringstream ports;
    for (size_t index = 0; index < services.size(); ++index) {
        if (index > 0) ports << ", ";
        ports << services[index].port << '/' << services[index].protocol << ':' << services[index].service;
    }
    std::ofstream output(scansFile, std::ios::app);
    if (!output || !(output << "INSERT INTO scans (ip, ports, scanned_at) VALUES ('"
        << sqlEscape(target) << "', '" << sqlEscape(ports.str()) << "', '"
        << sqlEscape(currentTimestamp()) << "');\n")) {
        error = "No se pudo guardar data/scans.sql.";
        return false;
    }
    return true;
}

std::string scanTargetServicesJson(const std::string& target, const std::string& ports, bool detailed) {
    if (!validIpOrHostname(target)) return R"({"error":"IP o hostname no válido"})";
    if (!validPortSpec(ports)) return R"({"error":"Especificación de puertos no válida"})";
    const std::string command = "\"" + nmapExecutable.string()
        + "\" -sT -T4 -Pn -n " + (detailed ? "-sV " : "") + "-p " + ports
        + " --max-retries 0 --host-timeout 15s --open " + target + " -oG - 2>NUL";
    FILE* process = _popen(command.c_str(), "r");
    if (!process) return R"({"error":"No se pudo ejecutar Nmap"})";

    std::vector<ScannedService> services;
    bool receivedNmapOutput = false;
    char buffer[4096] = {};
    while (fgets(buffer, sizeof(buffer), process)) {
        const std::string line(buffer);
        if (line.find("Nmap ") != std::string::npos || line.find("Host: ") != std::string::npos) receivedNmapOutput = true;
        const auto portsStart = line.find("Ports: ");
        if (portsStart == std::string::npos) continue;
        const std::string ports = line.substr(portsStart + 7);
        std::istringstream portEntries(ports);
        std::string entry;
        while (std::getline(portEntries, entry, ',')) {
            std::vector<std::string> fields;
            std::istringstream fieldStream(trim(entry));
            std::string field;
            while (std::getline(fieldStream, field, '/')) fields.push_back(field);
            if (fields.size() < 5) continue;
            services.push_back({fields[0], fields[1], fields[2], fields[4], fields.size() > 6 ? fields[6] : ""});
        }
    }
    const int exitCode = _pclose(process);
    if (exitCode != 0 && !receivedNmapOutput) return R"({"error":"Nmap no pudo completar el escaneo"})";

    std::string saveError;
    if (!saveScanSql(target, services, saveError)) {
        return "{\"error\":\"" + jsonEscape(saveError) + "\"}";
    }
    std::ostringstream output;
        output << "{\"target\":\"" << jsonEscape(target) << "\",\"ports\":\""
            << jsonEscape(ports) << "\",\"detailed\":" << (detailed ? "true" : "false") << ",\"services\":[";
    for (size_t index = 0; index < services.size(); ++index) {
        if (index > 0) output << ',';
        output << serviceJson(services[index]);
    }
    output << "],\"savedFile\":\"data/scans.sql\"}";
    return output.str();
}

void reply(SOCKET client, const std::string& body, const std::string& status = "200 OK") {
    const std::string response = "HTTP/1.1 " + status + "\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: "
        + std::to_string(body.size()) + "\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n" + body;
    send(client, response.c_str(), static_cast<int>(response.size()), 0);
}

void replyHtml(SOCKET client, const std::string& body) {
    const std::string response = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: "
        + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    send(client, response.c_str(), static_cast<int>(response.size()), 0);
}

void replyRedirect(SOCKET client, const std::string& location) {
    const std::string response = "HTTP/1.1 302 Found\r\nLocation: " + location
        + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    send(client, response.c_str(), static_cast<int>(response.size()), 0);
}

void handleClient(SOCKET client) {
    char buffer[8192] = {};
    const int received = recv(client, buffer, sizeof(buffer) - 1, 0);
    if (received <= 0) return;
    std::string request(buffer, received);
    const auto headerEnd = request.find("\r\n\r\n");
    const auto contentLengthHeader = request.find("Content-Length:");
    if (headerEnd != std::string::npos && contentLengthHeader != std::string::npos) {
        const auto lengthStart = contentLengthHeader + 15;
        const auto lengthEnd = request.find("\r\n", lengthStart);
        const size_t contentLength = std::stoul(trim(request.substr(lengthStart, lengthEnd - lengthStart)));
        const size_t bodyStart = headerEnd + 4;
        while (request.size() - bodyStart < contentLength) {
            const int more = recv(client, buffer, sizeof(buffer) - 1, 0);
            if (more <= 0) break;
            request.append(buffer, more);
        }
    }
    std::istringstream firstLine(request);
    std::string method, route;
    firstLine >> method >> route;
    if (method == "GET" && route == "/") return replyHtml(client, R"HTML(<!doctype html>
<html lang="es"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>Homelab Control</title>
<style>
:root{font-family:Segoe UI,system-ui,sans-serif;color:#edf4f1;background:#101b1b}*{box-sizing:border-box}body{margin:0;min-height:100vh;background:radial-gradient(circle at 12% 8%,#24534c 0,#101b1b 43%,#091010 100%)}main{width:min(1040px,calc(100% - 32px));margin:0 auto;padding:48px 0 64px}.eyebrow{color:#7de0b0;font-weight:700;letter-spacing:.12em;text-transform:uppercase;font-size:.78rem}h1{font-size:clamp(2.5rem,7vw,5.4rem);line-height:.92;margin:12px 0;color:#fff;max-width:700px}p{color:#adc4bd;line-height:1.55}.intro{max-width:620px;font-size:1.08rem}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:16px;margin-top:34px}.card{display:flex;flex-direction:column;min-height:190px;background:#182827e8;border:1px solid #31514a;border-radius:10px;padding:22px;box-shadow:0 18px 50px #050a1280}.card h2{margin:0 0 8px;color:#fff;font-size:1.2rem}.card p{margin:0 0 20px}.service-link{display:inline-flex;align-items:center;gap:8px;margin-top:auto;color:#91efc0;text-decoration:none;font-weight:700}.service-link:hover{text-decoration:underline}.admin{border-color:#b8a06a}.admin .service-link{color:#f3cf7a}.button{border:0;border-radius:8px;padding:11px 15px;background:#f3cf7a;color:#17201c;font-weight:700;cursor:pointer}.button:hover{background:#ffe19d}.scan-form{display:flex;gap:10px;flex-wrap:wrap}.scan-form input{flex:1;min-width:220px;border:1px solid #45645d;border-radius:8px;padding:11px;background:#0e1a19;color:#fff;font:inherit}.result{margin-top:14px;white-space:pre-wrap;color:#8ee8d7;font:14px Consolas,monospace}a{color:#91efc0}.tools{margin-top:16px}
</style></head><body><main><div class="eyebrow">Proyecto IA / servidor central</div><h1>Todo tu entorno, en un solo lugar.</h1><p class="intro">Este servidor es la entrada unica. Desde aqui puedes abrir IA, Info, el monitor GPU y Administracion sin cambiar de pestaña.</p><section class="grid"><article class="card"><h2>IA</h2><p>Accede al servidor local de modelos y sus endpoints compatibles con OpenAI.</p><a class="service-link" href="/ia">Abrir IA <span aria-hidden="true">→</span></a></article><article class="card"><h2>Monitor GPU</h2><p>Consulta temperatura, uso, memoria y consumo de la GPU en tiempo real.</p><a class="service-link" href="/gpu">Abrir monitor GPU <span aria-hidden="true">→</span></a></article><article class="card"><h2>Info</h2><p>Revisa el estado del sistema, CPU, RAM, discos, red y adaptadores.</p><a class="service-link" href="/info">Abrir Info <span aria-hidden="true">→</span></a></article><article class="card admin"><h2>Administracion</h2><p>Gestiona dispositivos y descubre equipos activos en la red local.</p><a class="service-link" href="/administracion">Abrir administracion <span aria-hidden="true">→</span></a></article></section><section class="card tools"><h2>Escanear servicios</h2><p>Introduce una IP o hostname para detectar sus puertos y servicios activos con Nmap.</p><div class="scan-form"><input id="target" type="text" placeholder="Ejemplo: 192.168.1.20" autocomplete="off"><button class="button" onclick="scanTarget()">Escanear IP</button></div><div id="result" class="result"></div></section></main><script>async function scanTarget(){const target=document.getElementById('target').value.trim();const result=document.getElementById('result');if(!target){result.textContent='Introduce una IP o hostname.';return}result.textContent='Escaneando servicios...';try{const response=await fetch('/api/scan',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({target})});const data=await response.json();if(data.error){result.textContent=data.error;return}result.textContent=data.target+'\n'+(data.services.length?data.services.map(service=>service.port+'/'+service.protocol+' '+service.service+(service.version?' - '+service.version:'')).join('\n'):'No se encontraron servicios abiertos.')+'\n\nGuardado en '+data.savedFile}catch(error){result.textContent='No se pudo completar el escaneo.'}}</script></body></html>)HTML");
    if (method == "GET" && route == "/ia") return replyRedirect(client, "http://127.0.0.1:8081");
    if (method == "GET" && route == "/gpu") return replyRedirect(client, "http://127.0.0.1:9090");
    if (method == "GET" && route == "/info") return replyRedirect(client, "http://127.0.0.1:10000");
    if (method == "GET" && route == "/administracion") return replyRedirect(client, "http://127.0.0.1:3000/");
    if (method == "GET" && route == "/api/health") return reply(client, R"({"status":"ok","service":"homelab-control-cpp"})");
    if (method == "GET" && route == "/api/devices") return reply(client, devicesJson());
    if (method == "GET" && route.rfind("/api/ping", 0) == 0) {
        const std::string target = queryValue(route, "target");
        if (target.empty()) return reply(client, R"({"error":"Debes indicar target"})", "400 Bad Request");
        return reply(client, pingJson(target));
    }
    if (method == "GET" && route == "/api/network/diagnostics") return reply(client, networkDiagnosticsJson());
    if (method == "GET" && route.rfind("/api/scan", 0) == 0) {
        const std::string network = queryValue(route, "network");
        return reply(client, scanNetworkJson(network.empty() ? "192.168.88.0/24" : network));
    }
    if (method == "POST" && route == "/api/scan") {
        const auto bodyStart = request.find("\r\n\r\n");
        const std::string body = bodyStart == std::string::npos ? "" : request.substr(bodyStart + 4);
        const std::string target = jsonValue(body, "target");
        if (target.empty()) return reply(client, R"({"error":"Debes indicar una IP o hostname"})", "400 Bad Request");
        const std::string ports = jsonValue(body, "ports").empty()
            ? "21,22,23,25,53,80,110,139,143,443,445,1433,3000,3306,3389,5432,8081,9090,10000"
            : jsonValue(body, "ports");
        const bool detailed = jsonValue(body, "mode") == "detailed";
        return reply(client, scanTargetServicesJson(target, ports, detailed));
    }
    if (method == "POST" && route == "/api/devices") {
        const auto bodyStart = request.find("\r\n\r\n");
        const std::string body = bodyStart == std::string::npos ? "" : request.substr(bodyStart + 4);
        const std::string ip = jsonValue(body, "ip");
        if (!validIpOrHostname(ip)) return reply(client, R"({"error":"IP o hostname no válido"})", "400 Bad Request");
        for (const auto& device : devices) if (device.ip == ip) return reply(client, R"({"error":"La IP ya existe"})", "409 Conflict");
        const Device device{
            "device-" + std::to_string(devices.size() + 1), ip, jsonValue(body, "name").empty() ? ip : jsonValue(body, "name")
        };
        if (!insertDevice(device) || !saveDatabaseSql()) return reply(client, R"({"error":"No se pudo guardar el dispositivo"})", "500 Internal Server Error");
        devices.push_back(device);
        return reply(client, R"({"saved":true})", "201 Created");
    }
    reply(client, R"({"error":"Not found"})", "404 Not Found");
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    if (!initializeDatabase()) {
        std::cerr << "No se pudo abrir data/devices.sql.\n";
        return 1;
    }
    loadDevices();
    WSADATA winsockData{};
    if (WSAStartup(MAKEWORD(2, 2), &winsockData) != 0) return 1;
    SOCKET server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(3000);
    if (server == INVALID_SOCKET || bind(server, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR || listen(server, 10) == SOCKET_ERROR) {
        std::cerr << "No se pudo abrir el puerto 3000.\n";
        WSACleanup();
        return 1;
    }
    std::cout << "Homelab Control C++ ejecutándose en http://localhost:3000\n";
    while (true) {
        SOCKET client = accept(server, nullptr, nullptr);
        if (client == INVALID_SOCKET) break;
        handleClient(client);
        closesocket(client);
    }
    closesocket(server);
    WSACleanup();
    sqlite3_close(database);
}