#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LOG_DIR="$SCRIPT_DIR/logs"
mkdir -p "$LOG_DIR"

TS="$(date '+%Y-%m-%d_%H-%M-%S')"
LOG_SQL="$LOG_DIR/${TS}_server.sql"

cat > "$LOG_SQL" <<'SQL'
CREATE TABLE IF NOT EXISTS system_info (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  timestamp TEXT NOT NULL,
  os_name TEXT NOT NULL,
  os_version TEXT NOT NULL,
  kernel TEXT NOT NULL,
  hostname TEXT NOT NULL,
  cpu TEXT NOT NULL,
  gpu TEXT NOT NULL,
  ram_total_mb TEXT NOT NULL,
  disk_total_gb TEXT NOT NULL,
  software TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS server_events (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  timestamp TEXT NOT NULL,
  event TEXT NOT NULL,
  status TEXT NOT NULL,
  detail TEXT NOT NULL,
  path TEXT NOT NULL,
  disk TEXT NOT NULL
);
SQL
fi

escape_sql() {
  printf "%s" "$1" | sed "s/'/''/g"
}

append_event() {
  local event="$1"
  local status="$2"
  local detail="$3"
  local path="$4"
  local disk="$5"
  local ts
  ts="$(date '+%Y-%m-%dT%H:%M:%S')"

  printf "INSERT INTO server_events (timestamp, event, status, detail, path, disk) VALUES ('%s', '%s', '%s', '%s', '%s', '%s');\n" \
    "$ts" \
    "$(escape_sql "$event")" \
    "$(escape_sql "$status")" \
    "$(escape_sql "$detail")" \
    "$(escape_sql "$path")" \
    "$(escape_sql "$disk")" >> "$LOG_SQL"
}

append_system_info() {
  local os_name="$(uname -s 2>/dev/null || echo Linux)"
  local os_version="$(uname -v 2>/dev/null || echo unknown)"
  local kernel="$(uname -r 2>/dev/null || echo unknown)"
  local hostname="$(hostname 2>/dev/null || echo unknown)"
  local cpu="$(lscpu 2>/dev/null | grep 'Model name' | head -n 1 | cut -d: -f2- | xargs || echo unknown)"
  local gpu="$(nvidia-smi --query-gpu=name --format=csv,noheader 2>/dev/null | head -n 1 || echo 'No NVIDIA GPU detected')"
  if [ -z "$gpu" ] || [ "$gpu" = "No NVIDIA GPU detected" ]; then
    gpu="$(lspci 2>/dev/null | grep -i 'VGA\|3D\|Display' | head -n 1 | cut -d: -f3- | xargs || echo 'No GPU detected')"
  fi
  local ram_total_mb="$(free -m 2>/dev/null | awk '/^Mem:/ {print $2}' || echo 0)"
  local disk_total_gb="$(df -BG / 2>/dev/null | awk 'NR==2 {gsub(/G/, "", $2); print $2}' || echo 0)"
  local software="$(uname -srm 2>/dev/null || echo Linux) | $(gcc --version 2>/dev/null | head -n 1 || echo gcc-no-disponible) | $(git --version 2>/dev/null || echo git-no-disponible)"
  local ts
  ts="$(date '+%Y-%m-%dT%H:%M:%S')"

  printf "INSERT INTO system_info (timestamp, os_name, os_version, kernel, hostname, cpu, gpu, ram_total_mb, disk_total_gb, software) VALUES ('%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s', '%s');\n" \
    "$ts" \
    "$(escape_sql "$os_name")" \
    "$(escape_sql "$os_version")" \
    "$(escape_sql "$kernel")" \
    "$(escape_sql "$hostname")" \
    "$(escape_sql "$cpu")" \
    "$(escape_sql "$gpu")" \
    "$(escape_sql "$ram_total_mb")" \
    "$(escape_sql "$disk_total_gb")" \
    "$(escape_sql "$software")" >> "$LOG_SQL"
}

append_system_info
append_event "startup" "ok" "Se inicia el sistema" "$SCRIPT_DIR" "Linux"

cleanup() {
  append_event "shutdown" "ok" "Se cierra el sistema" "$SCRIPT_DIR" "Linux"
}
trap cleanup EXIT

install_packages() {
  if command -v apt-get >/dev/null 2>&1; then
    sudo apt-get update
    sudo DEBIAN_FRONTEND=noninteractive apt-get install -y \
      build-essential cmake git python3 python3-pip pkg-config \
      libssl-dev zlib1g-dev libbz2-dev libreadline-dev libsqlite3-dev \
      curl llvm libncursesw5-dev xz-utils tk-dev libxml2-dev libxmlsec1-dev \
      libffi-dev liblzma-dev ffmpeg wget ca-certificates
  elif command -v dnf >/dev/null 2>&1; then
    sudo dnf install -y gcc gcc-c++ make cmake git python3 python3-pip pkgconf-pkg-config \
      openssl-devel zlib-devel bzip2-devel readline-devel sqlite-devel \
      libffi-devel xz-devel wget curl ca-certificates ffmpeg
  elif command -v yum >/dev/null 2>&1; then
    sudo yum install -y gcc gcc-c++ make cmake git python3 python3-pip pkgconf-pkg-config \
      openssl-devel zlib-devel bzip2-devel readline-devel sqlite-devel \
      libffi-devel xz-devel wget curl ca-certificates ffmpeg
  elif command -v pacman >/dev/null 2>&1; then
    sudo pacman -Syu --noconfirm base-devel cmake git python python-pip pkg-config \
      openssl zlib bzip2 readline sqlite libffi xz wget curl ffmpeg
  else
    echo "No se pudo detectar un gestor de paquetes compatible con Linux."
    exit 1
  fi
}

install_packages

if ! command -v git >/dev/null 2>&1; then
  echo "Falta git tras la instalación."
  exit 1
fi

if ! command -v cmake >/dev/null 2>&1; then
  echo "Falta cmake tras la instalación."
  exit 1
fi

if ! command -v g++ >/dev/null 2>&1; then
  echo "Falta g++ tras la instalación."
  exit 1
fi

LLAMA_DIR="$SCRIPT_DIR/llama.cpp"
if [ ! -d "$LLAMA_DIR" ]; then
  echo "Clonando llama.cpp..."
  git clone --depth 1 https://github.com/ggerganov/llama.cpp.git "$LLAMA_DIR"
fi

BUILD_DIR="$LLAMA_DIR/build"
cmake -S "$LLAMA_DIR" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" --config Release --target llama-server -j"$(nproc)"

SERVER_BIN="$BUILD_DIR/bin/llama-server"
if [ ! -f "$SERVER_BIN" ]; then
  SERVER_BIN="$BUILD_DIR/llama-server"
fi

if [ ! -f "$SERVER_BIN" ]; then
  echo "No se pudo encontrar llama-server tras compilar."
  exit 1
fi

APP_SRC="$(mktemp "${TMPDIR:-/tmp}/proyecto_linux.XXXXXX.cpp")"
APP_BIN="$SCRIPT_DIR/proyecto_linux"

cat > "$APP_SRC" <<'CPP'
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <chrono>
#include <ctime>
#include <unistd.h>

namespace fs = std::filesystem;

std::string EscapeSql(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (char c : value) {
        if (c == '\'') out += "''";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out;
}

std::string NowIso() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    tm local{};
    localtime_r(&t, &local);

    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S", &local);
    return std::string(buffer);
}

std::string LogName() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    tm local{};
    localtime_r(&t, &local);

    char buffer[64];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d_%H-%M-%S", &local);
    return std::string(buffer) + "_server.sql";
}

std::string ExecutableDir() {
    char buffer[4096];
    ssize_t len = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (len > 0) {
        buffer[len] = '\0';
        fs::path p(buffer);
        return p.parent_path().string();
    }

    char cwd[4096];
    if (getcwd(cwd, sizeof(cwd))) {
        return std::string(cwd);
    }
    return ".";
}

void AppendEvent(const fs::path& logPath, const std::string& event, const std::string& status,
                 const std::string& detail, const std::string& path, const std::string& disk) {
    std::ofstream out(logPath, std::ios::app);
    if (!out.is_open()) return;

    out << "INSERT INTO server_events (timestamp, event, status, detail, path, disk) VALUES ('"
        << NowIso() << "', '"
        << EscapeSql(event) << "', '"
        << EscapeSql(status) << "', '"
        << EscapeSql(detail) << "', '"
        << EscapeSql(path) << "', '"
        << EscapeSql(disk) << "');\n";
}

int main() {
    const std::string executableDir = ExecutableDir();
    const fs::path baseDir = fs::path(executableDir);
    const fs::path logDir = baseDir / "logs";
    fs::create_directories(logDir);

    const fs::path logFile = logDir / LogName();
    std::ofstream init(logFile, std::ios::app);
    if (init.is_open()) {
        init << "CREATE TABLE IF NOT EXISTS server_events ("
             << "id INTEGER PRIMARY KEY AUTOINCREMENT,"
             << "timestamp TEXT NOT NULL,"
             << "event TEXT NOT NULL,"
             << "status TEXT NOT NULL,"
             << "detail TEXT NOT NULL,"
             << "path TEXT NOT NULL,"
             << "disk TEXT NOT NULL"
             << ");\n";
        init.close();
    }

    const std::string path = baseDir.string();
    const std::string disk = "Linux";

    AppendEvent(logFile, "startup", "ok", "Programa arrancado en Linux", path, disk);
    std::cout << "Ejecutable Linux arrancado." << std::endl;
    std::cout << "Ruta: " << path << std::endl;
    std::cout << "Log SQL: " << logFile.string() << std::endl;

    sleep(5);

    AppendEvent(logFile, "shutdown", "ok", "Programa cerrado en Linux", path, disk);
    std::cout << "Programa finalizado correctamente." << std::endl;
    return 0;
}
CPP

g++ -std=c++17 -O2 "$APP_SRC" -o "$APP_BIN"

if [ ! -f "$APP_BIN" ]; then
  echo "No se pudo compilar el ejecutable Linux local."
  rm -f "$APP_SRC"
  exit 1
fi

rm -f "$APP_SRC"

MODEL_DIR="$SCRIPT_DIR/models"
mkdir -p "$MODEL_DIR"
MODEL_PATH=""
for f in "$MODEL_DIR"/*.gguf; do
  if [ -f "$f" ]; then
    MODEL_PATH="$f"
    break
  fi
done

if [ -z "$MODEL_PATH" ]; then
  echo "No hay modelos .gguf en $MODEL_DIR"
  echo "Coloca uno en esa carpeta antes de ejecutar el sistema."
  exit 1
fi

echo "Iniciando llama-server con: $MODEL_PATH"
"$SERVER_BIN" -m "$MODEL_PATH" --host 127.0.0.1 --port 8080 --ctx-size 2048 --n-predict 1024 >/tmp/llama_server.log 2>&1 &
SERVER_PID=$!

sleep 3

echo "Servidor lanzado en http://127.0.0.1:8080"
echo "Log SQL: $LOG_SQL"

echo "Ejecutando programa local..."
"$APP_BIN"
APP_EXIT=$?

if [ "$APP_EXIT" -ne 0 ]; then
  echo "El programa local terminó con error: $APP_EXIT"
  wait "$SERVER_PID" || true
  exit "$APP_EXIT"
fi

kill "$SERVER_PID" || true
wait "$SERVER_PID" || true

echo "Sistema finalizado correctamente."
