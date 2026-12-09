#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iostream>
#include <string>
#include <vector>
#include <cstdio>

#pragma comment(lib, "ws2_32.lib")

const int PORT = 10000;

std::string trim(const std::string& input) {
    const std::string spaces = " \t\r\n";
    size_t start = input.find_first_not_of(spaces);
    if (start == std::string::npos) return "";
    size_t end = input.find_last_not_of(spaces);
    return input.substr(start, end - start + 1);
}

std::string replaceAll(std::string text, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.length(), to);
        pos += to.length();
    }
    return text;
}

std::string htmlEscape(const std::string& input) {
    std::string result;
    result.reserve(input.size());
    for (char ch : input) {
        switch (ch) {
            case '&': result += "&amp;"; break;
            case '<': result += "&lt;"; break;
            case '>': result += "&gt;"; break;
            case '"': result += "&quot;"; break;
            case '\'': result += "&#39;"; break;
            default: result += ch; break;
        }
    }
    return result;
}

std::string execCommand(const std::string& command) {
    std::string result;
    FILE* pipe = _popen((command + " 2>nul").c_str(), "r");
    if (!pipe) {
        return result;
    }

    char buffer[4096];
    while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
        result += buffer;
    }

    _pclose(pipe);
    return result;
}

std::string makeRow(const std::string& label, const std::string& value) {
    std::string clean = replaceAll(value, "\r", "");
    clean = trim(clean);
    if (clean.empty()) clean = "No disponible";

    std::string escaped = htmlEscape(clean);
    escaped = replaceAll(escaped, "\n", "<br>");

    return "<div class=\"row\"><div class=\"label\">" + htmlEscape(label) + "</div><div class=\"value\">" + escaped + "</div></div>";
}

std::string collectSystemInfo() {
    std::string html =
        "<div class=\"container\">"
        "<h1>Informaci&oacute;n del equipo</h1>"
        "<div class=\"box\">";

    html += makeRow("Usuario", execCommand("echo %USERNAME%"));
    html += makeRow("Equipo", execCommand("hostname"));
    html += makeRow("Sistema", execCommand("powershell -NoLogo -NoProfile -NonInteractive -Command \"Get-CimInstance Win32_OperatingSystem | Select-Object Caption,Version,CSName | Format-List | Out-String -Width 4096\" 2>nul"));
    html += makeRow("CPU", execCommand("powershell -NoLogo -NoProfile -NonInteractive -Command \"Get-CimInstance Win32_Processor | Select-Object Name,NumberOfCores,MaxClockSpeed | Format-List | Out-String -Width 4096\" 2>nul"));
    html += makeRow("RAM", execCommand("powershell -NoLogo -NoProfile -NonInteractive -Command \"Get-CimInstance Win32_ComputerSystem | Select-Object TotalPhysicalMemory | Format-List | Out-String -Width 4096\" 2>nul"));
    html += makeRow("Discos", execCommand("powershell -NoLogo -NoProfile -NonInteractive -Command \"Get-CimInstance Win32_DiskDrive | Select-Object Model,Size | Format-Table -AutoSize | Out-String -Width 4096\" 2>nul"));
    html += makeRow("GPU", execCommand("powershell -NoLogo -NoProfile -NonInteractive -Command \"Get-CimInstance Win32_VideoController | Select-Object Name,AdapterRAM | Format-Table -AutoSize | Out-String -Width 4096\" 2>nul"));
    html += makeRow("IP Local", execCommand("powershell -NoLogo -NoProfile -NonInteractive -Command \"Get-NetIPAddress -AddressFamily IPv4 | Where-Object { $_.IPAddress -notlike '169.254.*' } | Select-Object IPAddress,InterfaceAlias | Format-Table -AutoSize | Out-String -Width 4096\" 2>nul"));
    html += makeRow("Adaptadores", execCommand("powershell -NoLogo -NoProfile -NonInteractive -Command \"Get-CimInstance Win32_NetworkAdapterConfiguration | Where-Object { $_.IPEnabled -eq $true } | Select-Object Description,DHCPEnabled,DNSServerSearchOrder,IPAddress,MACAddress | Format-List | Out-String -Width 4096\" 2>nul"));

    html += "</div></div>";
    return html;
}

std::string buildHtmlPage() {
    std::string page =
        "<!DOCTYPE html>"
        "<html lang=\"es\">"
        "<head>"
        "<meta charset=\"UTF-8\">"
        "<meta http-equiv=\"refresh\" content=\"30\">"
        "<title>Info PC</title>"
        "<style>"
        "body{font-family:Arial,sans-serif;background:#0f172a;color:#e2e8f0;margin:0;padding:24px;}"
        ".container{max-width:1100px;margin:0 auto;}"
        "h1{text-align:center;color:#7dd3fc;margin-bottom:20px;}"
        ".box{background:#111827;border:1px solid #334155;border-radius:12px;padding:16px;box-shadow:0 8px 25px rgba(0,0,0,0.25);}"
        ".row{display:grid;grid-template-columns:220px 1fr;gap:12px;padding:10px 8px;border-bottom:1px solid #1f2937;}"
        ".label{font-weight:bold;color:#93c5fd;}"
        ".value{color:#f8fafc;word-break:break-word;}"
        "@media (max-width:700px){.row{grid-template-columns:1fr;}}"
        "</style>"
        "</head><body>";

    page += collectSystemInfo();
    page += "</body></html>";
    return page;
}

int main() {
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cerr << "Error: no se pudo iniciar Winsock." << std::endl;
        return 1;
    }

    SOCKET serverSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (serverSocket == INVALID_SOCKET) {
        std::cerr << "Error: no se pudo crear el socket." << std::endl;
        WSACleanup();
        return 1;
    }

    sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_port = htons(PORT);
    serverAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(serverSocket, reinterpret_cast<sockaddr*>(&serverAddr), sizeof(serverAddr)) == SOCKET_ERROR) {
        std::cerr << "Error: no se pudo enlazar el puerto " << PORT << "." << std::endl;
        closesocket(serverSocket);
        WSACleanup();
        return 1;
    }

    if (listen(serverSocket, SOMAXCONN) == SOCKET_ERROR) {
        std::cerr << "Error: no se pudo poner el socket en escucha." << std::endl;
        closesocket(serverSocket);
        WSACleanup();
        return 1;
    }

    std::cout << "Servidor activo en http://127.0.0.1:" << PORT << std::endl;

    while (true) {
        sockaddr_in clientAddr{};
        int clientSize = sizeof(clientAddr);
        SOCKET clientSocket = accept(serverSocket, reinterpret_cast<sockaddr*>(&clientAddr), &clientSize);
        if (clientSocket == INVALID_SOCKET) {
            continue;
        }

        char buffer[4096] = {0};
        int received = recv(clientSocket, buffer, sizeof(buffer) - 1, 0);
        if (received > 0) {
            std::string request(buffer, received);
            if (request.find("GET") != std::string::npos) {
                std::string page = buildHtmlPage();
                std::string response = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + std::to_string(page.size()) + "\r\nConnection: close\r\n\r\n" + page;
                send(clientSocket, response.c_str(), static_cast<int>(response.size()), 0);
            }
        }

        closesocket(clientSocket);
    }

    closesocket(serverSocket);
    WSACleanup();
    return 0;
}
