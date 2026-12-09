# Sistema local de IA: implementacion completa

## Resumen

El sistema local ejecuta `llama-server` con un modelo GGUF y utiliza `proyecto.cpp` como cliente C++. El cliente puede:

- Consultar el modelo local mediante la API compatible con OpenAI.
- Consultar la GPU y mostrar un panel local.
- Descargar archivos publicos desde GitHub.
- Clonar repositorios completos de GitHub.
- Buscar repositorios en GitHub segun una necesidad.
- Recomendar el repositorio mas adecuado.
- Preguntar antes de descargar una recomendacion.
- Reiniciar `llama-server` mediante el comando `/reset`.
- Registrar eventos, uso de tokens y metricas de GPU en archivos SQL dentro de `logs`.

## Archivos principales

- `proyecto.cpp`: cliente local, comunicacion con el modelo, herramientas de GitHub, panel GPU y comandos.
- `build_and_run.bat`: compilacion, seleccion de modelos, arranque, apagado y reinicio del servidor.
- `configurar_modelo.ps1`: asistente grafico previo al arranque con el perfil recomendado y ajustes manuales mediante barras deslizantes.
- `build_and_run.sh`: flujo auxiliar para Linux.
- `models/`: modelos GGUF disponibles.
- `files/`: destino de archivos descargados y repositorios clonados.
- `logs/`: registros SQL de arranque, apagado, descargas y reinicios.
- `llama-*-bin-win-cuda-*-x64/`: binarios de `llama-server` para Windows. El lanzador detecta automaticamente la revision disponible.

## Arranque

Desde `G:\Proyecto IA` se puede utilizar:

```bat
iniciar-servidores.bat
```

El lanzador inicia los servicios del proyecto y despues ejecuta `llam.cpp/build_and_run.bat`.

Durante el arranque de `build_and_run.bat`:

1. Utiliza GCC de MSYS2 en `C:\msys64\mingw64` cuando esta disponible; en caso contrario, utiliza las herramientas C++ de Visual Studio.
2. Carga el entorno de compilacion de Visual Studio si `cl.exe` no esta disponible.
3. Compila con C++17:

```bat
g++ -std=c++17 -O2 proyecto.cpp -o proyecto.exe -lwinhttp -lws2_32
```

4. Busca `llama-server.exe` y los modelos GGUF.
5. Pregunta que modelo utilizar, o permite seleccionar `0` para iniciar todos.
6. Abre un asistente que toma como referencia el tamano del GGUF y la RAM/VRAM libre. La tabla muestra los valores recomendados para contexto, salida maxima, batch, cache y muestreo.
7. El usuario puede responder con `S` para aplicar la recomendacion, `N` para mantener la configuracion inicial o `C` para activar las barras deslizantes y definir cada valor. En modo manual, `S` aplica los ajustes elegidos.
8. Inicia `llama-server` en `127.0.0.1:8081` con los valores seleccionados.
9. Ejecuta el cliente local `proyecto.exe`.

El asistente conserva la configuracion elegida durante un `/reset`; no vuelve a mostrar la ventana hasta el siguiente arranque normal. Si se selecciona iniciar todos los modelos (`0`), calcula el perfil tomando como referencia el GGUF de mayor tamano y lo aplica a todos los servidores.

Cada respuesta del modelo anade una fila a `llama_usage` en el archivo SQL de la sesion. Registra los tokens de entrada, salida y total informados por la API, el acumulado de tokens de la sesion, el limite de tokens de la solicitud y el valor `-n` configurado para `llama-server`. Tambien guarda nombre de GPU, temperatura, uso, VRAM utilizada/total y porcentaje, consumo/limite de potencia y ventilador. Si la API o el controlador no proporciona una metrica, el campo correspondiente queda como `NULL`. El acumulado se reinicia al cerrar y volver a iniciar `proyecto.exe`.

## Requisitos

- Windows con GCC de MSYS2 en `C:\msys64\mingw64` o Visual Studio Build Tools con el componente de desarrollo C++.
- PowerShell.
- Conexion a Internet para GitHub.
- Git for Windows para clonar repositorios.
- Un modelo `.gguf` dentro de `llam.cpp/models`.
- Un binario compatible de `llama-server`.
- Una GPU NVIDIA es recomendable para el modo CUDA y el monitor GPU.

Git se instala con:

```powershell
winget install --id Git.Git -e --source winget --accept-source-agreements --accept-package-agreements
```

El programa busca Git en estas rutas como respaldo del `PATH`:

```text
C:\Program Files\Git\cmd\git.exe
C:\Program Files (x86)\Git\cmd\git.exe
```

## Descarga de archivos de GitHub

El comando manual es:

```text
/github URL [nombre-opcional]
```

Ejemplo:

```text
/github https://raw.githubusercontent.com/usuario/repositorio/main/config.json
```

El archivo se guarda en:

```text
G:\Proyecto IA\llam.cpp\files
```

Tambien se pueden utilizar dominios permitidos de GitHub como `github.com`, `www.github.com`, `raw.githubusercontent.com` y `api.github.com`. Solo se aceptan URLs HTTPS.

Medidas implementadas:

- Solo se permiten hosts de GitHub.
- El nombre del archivo se sanea para evitar rutas fuera de `files`.
- La descarga individual tiene un limite de 50 MiB.
- Los archivos incompletos se eliminan si la descarga falla.
- El resultado se registra en el log SQL.

## Clonacion de repositorios completos

Para clonar directamente un repositorio:

```text
/github https://github.com/usuario/repositorio
```

El resultado se guarda normalmente en:

```text
G:\Proyecto IA\llam.cpp\files\repositorio
```

Tambien se puede indicar el nombre de la carpeta:

```text
/github https://github.com/usuario/repositorio nombre-local
```

El programa ejecuta un clon completo con Git, sin `--depth`, por lo que conserva el historial del repositorio.

Comportamiento adicional:

- Solo acepta URLs con el formato `https://github.com/usuario/repositorio`.
- Rechaza rutas ambiguas, espacios, consultas y fragmentos.
- No sobrescribe una carpeta existente.
- Elimina la carpeta parcial si `git clone` termina con error.
- Registra el exito o el fallo en los logs SQL.

## Busqueda y recomendacion automatica

El modelo local puede recomendar un repositorio sin que el usuario conozca previamente su URL.

Ejemplo de solicitud:

```text
Necesito una plantilla SvelteKit sencilla para empezar un proyecto web.
```

El flujo es:

1. El modelo identifica que necesita buscar en GitHub.
2. Emite internamente una orden con este formato:

```text
[GITHUB_SEARCH=palabras clave]
```

3. `proyecto.cpp` consulta la API publica de busqueda de repositorios de GitHub.
4. La API devuelve hasta cinco resultados ordenados por estrellas.
5. El modelo recibe esos resultados y selecciona el candidato mas adecuado.
6. El modelo responde con una recomendacion interna:

```text
[GITHUB_RECOMMENDATION=https://github.com/usuario/repositorio|motivo breve]
```

7. El programa muestra la URL y el motivo.
8. El programa pregunta:

```text
Quieres descargar este repositorio completo? (s/n):
```

9. Solo una respuesta `s`, `S`, `si` o `SI` inicia la clonacion.
10. Una respuesta diferente cancela la descarga.

El modelo no puede descargar silenciosamente una recomendacion: siempre se solicita confirmacion antes del clon.

## Comandos disponibles

### `/github`

Descarga un archivo o clona un repositorio de GitHub segun la URL proporcionada.

```text
/github https://github.com/usuario/repositorio
/github https://raw.githubusercontent.com/usuario/repositorio/main/archivo.txt
```

### `/reset`

Reinicia `llama-server` manteniendo el modelo y la configuracion seleccionados.

```text
/reset
```

El cliente devuelve el codigo de salida `42`. `build_and_run.bat` interpreta ese codigo y:

1. Detiene los procesos `llama-server.exe`.
2. Espera brevemente para liberar recursos.
3. Inicia de nuevo el servidor con los mismos argumentos.
4. Vuelve a ejecutar el cliente.

En el modo de multiples modelos, `/reset` vuelve a la rutina que inicia todos los modelos.

### `/bye`

Cierra el cliente y detiene `llama-server` sin reiniciarlo.

```text
/bye
```

### Texto normal

Cualquier entrada que no sea un comando se envia al modelo local como mensaje de usuario.

## Panel GPU

El cliente inicia un panel local en:

```text
http://127.0.0.1:9090
```

El panel muestra, cuando estan disponibles:

- Temperatura y uso de GPU.
- Memoria VRAM utilizada y total.
- Consumo y limite de potencia.
- Velocidad del ventilador.
- Uso de CPU y memoria RAM.
- Temperatura y consumo de CPU.
- Grafica historica del uso de GPU.

La API del panel esta disponible en:

```text
http://127.0.0.1:9090/api/gpu
```

## Registro SQL

El programa crea archivos con formato:

```text
logs\AAAA-MM-DD_HH-MM-SS_server.sql
```

Los registros incluyen eventos como:

- `startup`: inicio del cliente.
- `shutdown`: cierre normal.
- `reset`: solicitud de reinicio.
- `github_download`: descarga de un archivo.
- `github_repository_clone`: clonacion de un repositorio.

Cada evento registra fecha, estado, detalle, ruta y unidad de disco.

## Limitaciones actuales

- La busqueda utiliza la API publica de GitHub y depende de la conexion a Internet.
- La API publica puede aplicar limites de solicitudes si se realizan muchas busquedas.
- Solo se consideran repositorios publicos de GitHub.
- El modelo recomienda usando los datos devueltos por GitHub; la seleccion no sustituye una revision humana.
- El sistema no instala dependencias ni ejecuta automaticamente el codigo descargado.
- Un repositorio no se vuelve a clonar si su carpeta de destino ya existe.
- `/reset` necesita ejecutarse desde `build_and_run.bat` para que el lanzador pueda reiniciar el proceso.

## Verificacion realizada

Se comprobo que:

- `proyecto.cpp` compila con GCC de MSYS2 usando C++17.
- `std::filesystem` esta habilitado en `build_and_run.bat`.
- La ruta explicita de Git se utiliza cuando el `PATH` del proceso es antiguo.
- Los diagnósticos del archivo C++ no muestran errores.
- El flujo de `/reset` devuelve el codigo esperado para el lanzador.
