#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

struct ServerDefinition {
    std::wstring name;
    std::wstring executable;
};

struct RunningServer {
    ServerDefinition definition;
    PROCESS_INFORMATION process{};
};

fs::path executableDirectory() {
    std::wstring buffer(MAX_PATH, L'\0');
    DWORD length = 0;
    do {
        buffer.resize(buffer.size() * 2);
        length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    } while (length == buffer.size());
    buffer.resize(length);
    return fs::path(buffer).parent_path();
}

bool startServer(const ServerDefinition& definition, const fs::path& executablePath, const fs::path& workingDirectory, RunningServer& running) {
    std::wstring commandLine = L"\"" + executablePath.wstring() + L"\"";
    std::vector<wchar_t> mutableCommand(commandLine.begin(), commandLine.end());
    mutableCommand.push_back(L'\0');
    STARTUPINFOW startupInfo{};
    startupInfo.cb = sizeof(startupInfo);
    if (!CreateProcessW(
        executablePath.c_str(),
        mutableCommand.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NEW_PROCESS_GROUP,
        nullptr,
        workingDirectory.c_str(),
        &startupInfo,
        &running.process)) {
        std::wcerr << L"No se pudo iniciar " << definition.name << L". Error: " << GetLastError() << L"\n";
        return false;
    }
    running.definition = definition;
    std::wcout << L"Servidor iniciado: " << definition.name << L" (PID " << running.process.dwProcessId << L")\n";
    return true;
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    const fs::path managerDirectory = executableDirectory();
    const fs::path projectRoot = managerDirectory.parent_path().parent_path();
    const std::vector<ServerDefinition> serverDefinitions = {
        {L"devices", L"homelab-server.exe"}
    };
    std::vector<RunningServer> runningServers;

    for (const auto& definition : serverDefinitions) {
        RunningServer running;
        if (startServer(definition, managerDirectory / definition.executable, projectRoot, running)) {
            runningServers.push_back(running);
        }
    }
    if (runningServers.empty()) return 1;

    std::vector<HANDLE> processHandles;
    for (const auto& running : runningServers) processHandles.push_back(running.process.hProcess);
    std::wcout << L"Homelab Manager ejecutándose con " << processHandles.size() << L" servidor(es).\n";
    const DWORD result = WaitForMultipleObjects(static_cast<DWORD>(processHandles.size()), processHandles.data(), FALSE, INFINITE);
    if (result >= WAIT_OBJECT_0 && result < WAIT_OBJECT_0 + processHandles.size()) {
        const size_t stoppedIndex = result - WAIT_OBJECT_0;
        std::wcerr << L"El servidor " << runningServers[stoppedIndex].definition.name << L" se detuvo.\n";
    }
    for (auto& running : runningServers) {
        TerminateProcess(running.process.hProcess, 0);
        CloseHandle(running.process.hThread);
        CloseHandle(running.process.hProcess);
    }
    return 1;
}
