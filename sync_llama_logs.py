from __future__ import annotations

import argparse
import hashlib
import os
import sys
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import List, Optional, Tuple

import psycopg


PROJECT_DIR = Path(__file__).resolve().parent
LOG_DIR = PROJECT_DIR / "llam.cpp" / "logs"


def get_database_url() -> Optional[str]:
    database_url = os.environ.get("DATABASE_URL")
    if database_url:
        return database_url

    env_file = PROJECT_DIR / ".env"
    try:
        lines = env_file.read_text(encoding="utf-8-sig").splitlines()
    except FileNotFoundError:
        return None
    except OSError as error:
        print(
            f"No se pudo leer .env ({type(error).__name__}).",
            file=sys.stderr,
        )
        return None

    for line in lines:
        key, separator, value = line.partition("=")
        if not separator or key.strip() != "DATABASE_URL":
            continue
        value = value.strip()
        if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
            value = value[1:-1]
        return value or None
    return None


def read_log_file(path: Path) -> Tuple[str, bytes, str]:
    data = path.read_bytes()
    if b"\0" in data:
        raise ValueError("el archivo parece binario")

    try:
        return data.decode("utf-8-sig"), data, "UTF-8"
    except UnicodeDecodeError:
        try:
            return data.decode("cp1252"), data, "Windows-1252"
        except UnicodeDecodeError:
            return data.decode("utf-8-sig", errors="replace"), data, "UTF-8 con reemplazo"


def collect_logs() -> Tuple[List[tuple], List[str]]:
    rows = []
    warnings = []

    if not LOG_DIR.is_dir():
        return rows, [f"No existe la carpeta de logs: {LOG_DIR}"]

    for path in sorted(LOG_DIR.rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue

        try:
            content, raw_data, encoding = read_log_file(path)
            relative_name = path.relative_to(LOG_DIR).as_posix()
            modified_at = datetime.fromtimestamp(path.stat().st_mtime, tz=timezone.utc)
            rows.append(
                (
                    modified_at,
                    relative_name,
                    content,
                    hashlib.sha256(raw_data).hexdigest(),
                )
            )
            if encoding != "UTF-8":
                warnings.append(f"{relative_name}: decodificado como {encoding}")
        except (OSError, ValueError) as error:
            warnings.append(f"{path.name}: no se pudo leer ({type(error).__name__})")

    return rows, warnings


def sync_once() -> bool:
    database_url = get_database_url()
    if not database_url:
        print(
            "Falta DATABASE_URL. Configura la conexión PostgreSQL en el archivo .env.",
            file=sys.stderr,
        )
        return False

    rows, warnings = collect_logs()
    for warning in warnings:
        print(f"Aviso: {warning}", file=sys.stderr)

    inserted = 0
    skipped = 0
    try:
        with psycopg.connect(database_url, connect_timeout=10) as connection:
            with connection.cursor() as cursor:
                cursor.execute(
                    """
                    CREATE TABLE IF NOT EXISTS public.logs_llama (
                        id BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
                        fecha TIMESTAMPTZ NOT NULL,
                        nombre_archivo TEXT NOT NULL,
                        contenido TEXT NOT NULL,
                        sha256 CHAR(64) NOT NULL,
                        importado_en TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
                        CONSTRAINT logs_llama_archivo_sha256_uk
                            UNIQUE (nombre_archivo, sha256)
                    )
                    """
                )

                for fecha, nombre_archivo, contenido, sha256 in rows:
                    cursor.execute(
                        """
                        INSERT INTO public.logs_llama
                            (fecha, nombre_archivo, contenido, sha256)
                        VALUES (%s, %s, %s, %s)
                        ON CONFLICT (nombre_archivo, sha256) DO NOTHING
                        """,
                        (fecha, nombre_archivo, contenido, sha256),
                    )
                    if cursor.rowcount:
                        inserted += 1
                    else:
                        skipped += 1
    except psycopg.Error as error:
        print(
            f"Error de PostgreSQL ({type(error).__name__}). "
            "Comprueba la red, el servidor y DATABASE_URL en .env.",
            file=sys.stderr,
        )
        return False

    print(
        f"Sincronización terminada: {inserted} insertados, "
        f"{skipped} sin cambios; {len(warnings)} avisos."
    )
    return not warnings


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Sincroniza los archivos de llam.cpp/logs con PostgreSQL."
    )
    parser.add_argument(
        "--watch",
        action="store_true",
        help="repite la sincronización periódicamente hasta detener el programa",
    )
    parser.add_argument(
        "--interval",
        type=int,
        default=30,
        help="segundos entre sincronizaciones en modo --watch (por defecto: 30)",
    )
    args = parser.parse_args()

    if args.interval < 1:
        parser.error("--interval debe ser un número entero mayor que cero")

    if not args.watch:
        return 0 if sync_once() else 1

    print(f"Vigilando {LOG_DIR} cada {args.interval} segundos. Ctrl+C para salir.")
    try:
        while True:
            sync_once()
            time.sleep(args.interval)
    except KeyboardInterrupt:
        print("\nVigilancia detenida.")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
