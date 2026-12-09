# Homelab Control C++

Servidor HTTP para Windows con un administrador de procesos que puede iniciar varios servidores y guarda los dispositivos en un script SQL (`data/devices.sql`).

## Estructura

- `src/server.cpp`: servidor HTTP de dispositivos.
- `src/manager.cpp`: administrador que inicia y vigila los servidores configurados.
- `data/`: datos persistentes en SQL.
- `third_party/`: SQLite embebido.
- `tools/nmap/`: Nmap local usado para descubrir equipos.
- `build/bin/`: ejecutables compilados.

## Compilar con Visual Studio

Abre **Developer Command Prompt for VS** en esta carpeta:

```powershell
.\build-msvc.bat
```

El script inicializa automáticamente MSVC y enlaza Winsock.

Después ejecuta el administrador directamente:

```powershell
.\build\bin\homelab-manager.exe
```

El manager inicia `homelab-server.exe` mediante código y mantiene el proceso principal. Para añadir más servidores en el futuro, agrega otra entrada a `serverDefinitions` en `src/manager.cpp`.

No hace falta ejecutar ningún `.bat` para iniciar el sistema. El script opcional `start-server.bat` solo abre el manager en una consola independiente.

Para añadir una IP mediante la API:

```powershell
Invoke-RestMethod http://localhost:3000/api/devices -Method Post -ContentType 'application/json' -Body '{"ip":"192.168.1.20","name":"nas"}'
```

Para descubrir equipos en `192.168.88.0/24`, el panel ejecuta el Nmap local de `tools/nmap/` mediante `GET /api/scan` usando `nmap -sn`. Cada IP activa se guarda automáticamente en `data/devices.sql` y las IP ya existentes no se duplican. También se puede indicar otra red IPv4 en formato CIDR:

```powershell
Invoke-RestMethod 'http://localhost:3000/api/scan?network=192.168.1.0/24'
```

La red se valida antes de construir el comando Nmap; solo se aceptan rangos IPv4 CIDR con prefijo entre `/0` y `/32`.

Para escanear los servicios de una IP concreta, usa `POST /api/scan`:

```powershell
Invoke-RestMethod http://localhost:3000/api/scan -Method Post -ContentType 'application/json' -Body '{"target":"192.168.1.20"}'
```

El escaneo usa TCP connect y una lista de puertos habituales. Los resultados se guardan en `data/scans.sql`, con una fila por escaneo y las columnas `ip`, `ports` y `scanned_at`. La salida lógica es `ip | puertos | fecha`.

Escribe las IPs separadas por comas o espacios. Para consultar la API:

```powershell
Invoke-RestMethod http://localhost:3000/api/health
Invoke-RestMethod http://localhost:3000/api/devices
Invoke-RestMethod 'http://localhost:3000/api/ping?target=192.168.88.1'
Invoke-RestMethod http://localhost:3000/api/network/diagnostics
```

`/api/ping` comprueba disponibilidad y latencia de un equipo. `/api/network/diagnostics` devuelve las interfaces configuradas y la tabla de rutas de Windows para preparar el inventario y la topología.

`CMakeLists.txt` queda incluido para equipos que sí tengan CMake instalado.

Si existe un `data/devices.json` anterior, sus dispositivos se migran automáticamente al crear `data/devices.sql`.