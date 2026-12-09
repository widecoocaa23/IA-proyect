# Proyecto IA

## Descripcion general

Proyecto local para ejecutar modelos de inteligencia artificial, administrar servicios del equipo, consultar informacion del sistema y descargar o clonar repositorios publicos de GitHub.

El proyecto esta organizado en tres servicios principales:

1. `llam.cpp`: cliente de IA local y servidor de monitorizacion GPU.
2. `Web administracion`: panel HTTP para administrar dispositivos y descubrir equipos de la red.
3. `Info`: servidor HTTP con informacion del sistema y monitorizacion local.

El lanzador principal es `iniciar-servidores.bat`.

## Inicio general

Desde la raiz del proyecto:

```bat
cd /d "G:\Proyecto IA"
iniciar-servidores.bat
```

El lanzador comprueba que existan los tres subproyectos y los inicia en este orden:

- Web administracion: `http://127.0.0.1:3000`
- Info: `http://127.0.0.1:10000`
- Cliente IA y `llama-server`: `http://127.0.0.1:8081`

El panel GPU del cliente IA se sirve en:

```text
http://127.0.0.1:9090
```

## Centro de servidores

El servidor central de Web administracion (`http://127.0.0.1:3000`) funciona como unica entrada para acceder a los servicios mediante estas rutas:

- `IA`: `http://127.0.0.1:3000/ia`
- `Monitor GPU`: `http://127.0.0.1:3000/gpu`
- `Info`: `http://127.0.0.1:3000/info`
- `Administracion`: `http://127.0.0.1:3000/administracion`

El servidor central redirige cada ruta al servicio correspondiente y los enlaces se abren en la misma pestana del navegador.

## Estructura del proyecto

```text
G:\Proyecto IA
|-- iniciar-servidores.bat
|-- PROYECTO_AI.md
|-- Info
|   |-- info.cpp
|   |-- run.bat
|   `-- dll
|-- llam.cpp
|   |-- proyecto.cpp
|   |-- build_and_run.bat
|   |-- build_and_run.sh
|   |-- IMPLEMENTACION.md
|   |-- files
|   |-- logs
|   |-- models
|   `-- llama-b11064-bin-win-cuda-13.4-x64
`-- Web administracion
    |-- src
    |-- data
    |-- tools
    |-- third_party
    |-- CMakeLists.txt
    |-- build-msvc.bat
    `-- README.md
```

## Cliente de IA local

El cliente de IA esta implementado en `llam.cpp/proyecto.cpp` y se comunica con `llama-server` mediante WinHTTP y el endpoint compatible con OpenAI:

```text
http://127.0.0.1:8081/v1/chat/completions
```

El sistema:

- Permite seleccionar un modelo GGUF al arrancar.
- Permite iniciar todos los modelos disponibles seleccionando `0`.
- Ajusta los tokens segun la RAM y VRAM disponibles.
- Inicia `llama-server` en `127.0.0.1:8081`; el puerto `8080` estaba ocupado por otro proceso del equipo.
- Espera a que el endpoint `/health` este listo antes de iniciar `proyecto.exe`.
- Muestra el uso de GPU, CPU, RAM, temperatura y consumo.
- Envia texto normal al modelo local.
- Mantiene un registro SQL de eventos del servidor.

Los modelos se colocan en:

```text
G:\Proyecto IA\llam.cpp\models
```

## Comandos del cliente IA

### `/github`

Descarga un archivo o clona un repositorio de GitHub.

Clonar un repositorio completo:

```text
/github https://github.com/usuario/repositorio
```

Descargar un archivo:

```text
/github https://raw.githubusercontent.com/usuario/repositorio/main/archivo.txt
```

Los resultados se guardan en:

```text
G:\Proyecto IA\llam.cpp\files
```

Los repositorios se guardan en una carpeta con su nombre. Se utiliza un clon completo con Git, incluyendo el historial.

### `/reset`

Reinicia `llama-server` sin cerrar el lanzador principal:

```text
/reset
```

El cliente devuelve el codigo `42`. `build_and_run.bat` interpreta ese codigo, detiene el servidor y vuelve a iniciarlo con el mismo modelo y los mismos parametros.

En el modo de varios modelos se vuelven a iniciar todos los servidores.

### `/bye`

Cierra el cliente y detiene `llama-server`:

```text
/bye
```

### Texto normal

Cualquier texto que no sea un comando se envia al modelo local para obtener una respuesta.

## Busqueda y recomendacion de repositorios

El modelo puede buscar repositorios de GitHub basandose en una necesidad descrita en lenguaje natural.

Ejemplo:

```text
Necesito una plantilla SvelteKit sencilla para crear una aplicacion web.
```

Flujo automatico:

1. El modelo emite una orden interna `[GITHUB_SEARCH=palabras clave]`.
2. El cliente consulta la API publica de busqueda de repositorios de GitHub.
3. Se obtienen hasta cinco resultados ordenados por estrellas.
4. El modelo compara los resultados.
5. El modelo recomienda el repositorio mas adecuado y explica brevemente el motivo.
6. El sistema pregunta si el usuario quiere descargarlo.
7. Solo `s`, `S`, `si` o `SI` confirma la descarga.
8. El cliente ejecuta `git clone` y guarda el repositorio dentro de `llam.cpp/files`.

El modelo nunca clona automaticamente una recomendacion sin confirmacion del usuario.

## Seguridad de GitHub

Se implementaron controles para limitar las descargas:

- Las descargas individuales solo aceptan HTTPS.
- Solo se permiten hosts relacionados con GitHub.
- Los nombres de archivo se limpian para impedir rutas fuera de `files`.
- Las descargas individuales tienen un limite de 50 MiB.
- Los archivos incompletos se eliminan.
- Los repositorios solo aceptan el formato `https://github.com/usuario/repositorio`.
- No se sobrescriben carpetas de repositorios existentes.
- Si un clon falla, se elimina la carpeta parcial.
- El proyecto no ejecuta automaticamente el codigo descargado.

## Git

Git for Windows fue instalado para permitir la clonacion de repositorios.

Instalacion mediante `winget`:

```powershell
winget install --id Git.Git -e --source winget --accept-source-agreements --accept-package-agreements
```

Version verificada durante la implementacion:

```text
git version 2.55.0.windows.3
```

El cliente busca Git en el `PATH` y tambien en estas rutas:

```text
C:\Program Files\Git\cmd\git.exe
C:\Program Files (x86)\Git\cmd\git.exe
```

## Reinicio del servidor

El reinicio se implemento coordinando dos componentes:

### Cliente C++

Cuando recibe `/reset`:

1. Marca que se solicito un reinicio.
2. Detiene el panel GPU.
3. Registra el evento `reset`.
4. Devuelve el codigo de salida `42`.

### Lanzador batch

Cuando `build_and_run.bat` recibe el codigo `42`:

1. Detiene `llama-server.exe`.
2. Espera para liberar RAM y VRAM.
3. Inicia de nuevo el servidor con el modelo seleccionado.
4. Ejecuta otra vez `proyecto.exe`.

## Panel GPU e informacion local

El monitor GPU de `llam.cpp` esta disponible en:

```text
http://127.0.0.1:9090
```

Incluye:

- Temperatura de GPU.
- Porcentaje de uso.
- Memoria VRAM usada y total.
- Consumo y limite de potencia.
- Velocidad del ventilador.
- Uso del procesador.
- Memoria RAM usada y total.
- Temperatura y consumo del procesador.
- Grafica historica del uso de GPU.

El servicio `Info` se compila con MSYS2/MinGW y se sirve en:

```text
http://127.0.0.1:10000
```

`Info/run.bat`:

- Compila `info.cpp` con C++17.
- Usa Winsock.
- Copia las DLL necesarias a `Info/dll`.
- Detiene una instancia anterior de `InfoPC.exe`.
- Inicia el servidor HTTP local.

## Web administracion

`Web administracion` es un servidor HTTP en C++ para gestionar dispositivos de la red local.

Ruta:

```text
http://127.0.0.1:3000
```

Componentes:

- `src/server.cpp`: servidor HTTP y API de dispositivos.
- `src/manager.cpp`: administrador de procesos.
- `data/devices.sql`: persistencia de dispositivos.
- `data/scans.sql`: historial SQL de servicios detectados por IP.
- `data/devices.json`: datos anteriores que pueden migrarse.
- `third_party/sqlite3.c` y `sqlite3.h`: SQLite embebido.
- `tools/nmap`: Nmap local para descubrir equipos.
- `CMakeLists.txt`: configuracion opcional de CMake.
- `build-msvc.bat`: compilacion con Visual Studio.

API disponible:

```powershell
Invoke-RestMethod http://localhost:3000/api/health
Invoke-RestMethod http://localhost:3000/api/devices
Invoke-RestMethod http://localhost:3000/api/devices -Method Post -ContentType 'application/json' -Body '{"ip":"192.168.1.20","name":"nas"}'
Invoke-RestMethod http://localhost:3000/api/scan
Invoke-RestMethod http://localhost:3000/api/scan -Method Post -ContentType 'application/json' -Body '{"target":"192.168.1.20"}'
```

El escaneo de red utiliza Nmap con `nmap -sn`. Para escanear servicios de una IP concreta, la interfaz usa `POST /api/scan` con un cuerpo como `{"target":"192.168.1.20"}`. Nmap utiliza TCP connect (`-sT`) y una lista de puertos habituales, incluyendo los puertos de este proyecto. Cada resultado se guarda en `Web administracion/data/scans.sql`.

La interfaz web incluye un formulario para introducir la IP o hostname y muestra los servicios detectados con:

- Puerto.
- Estado.
- Protocolo.
- Nombre del servicio.
- Campo de version reservado para futuras detecciones detalladas.

Cada escaneo se guarda como una fila SQL con la IP, sus puertos y la fecha. La consulta produce una línea lógica con el formato `ip | puertos | fecha`:

```sql
SELECT ip, ports, scanned_at
FROM scans
ORDER BY scanned_at;
```

## Logs y persistencia

El cliente IA guarda logs en:

```text
G:\Proyecto IA\llam.cpp\logs
```

Los archivos tienen este formato:

```text
AAAA-MM-DD_HH-MM-SS_server.sql
```

Se registran eventos como:

- `startup`: inicio del programa.
- `shutdown`: cierre normal.
- `reset`: solicitud de reinicio.
- `github_download`: descarga individual.
- `github_repository_clone`: clonacion completa.

Cada evento incluye timestamp, estado, detalle, ruta y unidad de disco.

La administracion web mantiene los dispositivos en:

```text
G:\Proyecto IA\Web administracion\data\devices.sql
```

El historial de escaneos de servicios se mantiene en:

```text
G:\Proyecto IA\Web administracion\data\scans.sql
```

## Compilacion

### Cliente IA en Windows

```bat
cd /d "G:\Proyecto IA\llam.cpp"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
cl /nologo /EHsc /std:c++17 proyecto.cpp /link winhttp.lib
```

El estandar C++17 es necesario porque el cliente utiliza `std::filesystem`.

### Cliente IA en Linux

El script auxiliar es:

```bash
cd llam.cpp
./build_and_run.sh
```

El script comprueba dependencias, prepara `llama-server`, compila un cliente local y registra eventos en SQL.

### Web administracion

```bat
cd /d "G:\Proyecto IA\Web administracion"
build-msvc.bat
```

## Requisitos generales

- Windows.
- Visual Studio Build Tools con desarrollo C++.
- MSYS2/MinGW para el servicio `Info`.
- PowerShell.
- Git for Windows.
- Conexion a Internet para GitHub y Nmap actualizado si se requieren escaneos.
- Modelos GGUF en `llam.cpp/models`.
- `llama-server.exe` compatible con el modelo y, opcionalmente, CUDA/NVIDIA.

## Limitaciones actuales

- Las busquedas dependen de la API publica de GitHub y de sus limites de solicitudes.
- Solo se consideran repositorios publicos.
- El modelo recomienda repositorios, pero la decision final de descarga es del usuario.
- Los repositorios existentes no se sobrescriben automaticamente.
- El sistema descarga y clona, pero no instala dependencias ni ejecuta el codigo descargado.
- El reinicio mediante `/reset` requiere que el cliente haya sido iniciado por `build_and_run.bat`.
- El escaneo de servicios analiza una lista de puertos habituales y puede no detectar servicios que escuchen en puertos no incluidos.
- La disponibilidad de metricas depende de que NVIDIA-SMI y las herramientas de sensores esten instaladas.

## Derechos de autor

La informacion de derechos de autor y licencias esta en el [README.md](README.md) de la raiz.

## Estado de implementacion

Se implemento y verifico:

- Compilacion del cliente con C++17.
- Descarga segura de archivos desde GitHub.
- Clonacion completa de repositorios.
- Instalacion y deteccion de Git.
- Busqueda automatica de repositorios.
- Recomendacion basada en la necesidad del usuario.
- Confirmacion antes de descargar.
- Reinicio del servidor mediante `/reset`.
- Servidor central en `Web administracion` con accesos internos a IA, monitor GPU, Info y Administracion.
- Cambio del servidor IA al puerto `8081` para evitar conflictos con procesos del equipo.
- Comprobacion de disponibilidad de `llama-server` antes de ejecutar el cliente IA.
- Escaneo de servicios por IP o hostname mediante Nmap.
- Persistencia del historial de escaneos en SQL, con una fila por escaneo.
- Registro SQL de los eventos principales.
- Documentacion detallada en `llam.cpp/IMPLEMENTACION.md`.
