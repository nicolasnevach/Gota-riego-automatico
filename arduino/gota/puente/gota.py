# =====================================================================
#  GOTA - PROGRAMA PUENTE
#  Examen Final - Integración Tecnológica - Escuela Da Vinci
#  Autor: Nicolás Nevach
#
#  QUÉ HACE
#  1. Recibe por USB (puerto serie) los datos JSON que manda el Arduino.
#  2. Los guarda en una base de datos SQLite, cada uno con fecha y hora.
#  3. Muestra un dashboard en http://localhost:8000 que lee esa base.
#  4. Le pasa al Arduino las órdenes que se tocan en el dashboard.
#
#  CÓMO SE USA
#    python gota.py              Con el Arduino conectado (busca el puerto solo)
#    python gota.py COM5         Con el Arduino, indicando el puerto
#    python gota.py --simular    Sin Arduino: genera datos de prueba
#
#  Para usar el Arduino hace falta pyserial:  pip install pyserial
#  El modo simulación funciona solo con Python, sin instalar nada.
# =====================================================================


# ---------------------------------------------------------------------
#  1) LIBRERÍAS
# ---------------------------------------------------------------------
import csv
import io
import json
import queue
import random
import sqlite3
import sys
import threading
import time
from datetime import datetime, timedelta
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse


# ---------------------------------------------------------------------
#  2) CONFIGURACIÓN
# ---------------------------------------------------------------------
CARPETA = Path(__file__).resolve().parent
BASE_DE_DATOS = CARPETA / "gota.db"
PAGINA = CARPETA / "web" / "index.html"
PUERTO_WEB = 8000
VELOCIDAD_SERIE = 9600          # Tiene que ser igual a Serial.begin() del .ino
SEGUNDOS_SIN_DATOS = 5          # Después de esto, el Arduino figura desconectado


# ---------------------------------------------------------------------
#  3) VARIABLES COMPARTIDAS
# ---------------------------------------------------------------------
ordenes = queue.Queue()         # Órdenes del dashboard que esperan salir
candado = threading.Lock()      # Evita que dos hilos usen la base a la vez
fuente = "ARDUINO"              # "ARDUINO" o "SIMULACION"
ultimo_dato = 0.0               # Momento en que llegó la última lectura


# =====================================================================
#  BASE DE DATOS
# =====================================================================

def abrir_base():
    """Abre la base (la crea si no existe) y arma las dos tablas."""
    conexion = sqlite3.connect(BASE_DE_DATOS, check_same_thread=False)
    conexion.row_factory = sqlite3.Row
    conexion.executescript("""
        CREATE TABLE IF NOT EXISTS lecturas (
            id          INTEGER PRIMARY KEY AUTOINCREMENT,
            fecha       TEXT    NOT NULL,   -- marca de tiempo
            humedad     INTEGER NOT NULL,   -- % de humedad de la tierra
            crudo       INTEGER,            -- valor directo del sensor (0-1023)
            temperatura REAL,               -- °C, vacío si el sensor no respondió
            umbral      INTEGER,            -- % por debajo del cual riega
            regando     INTEGER NOT NULL,   -- 1 = motor encendido
            estado      TEXT    NOT NULL,
            fuente      TEXT    NOT NULL    -- ARDUINO o SIMULACION
        );
        CREATE TABLE IF NOT EXISTS eventos (
            id      INTEGER PRIMARY KEY AUTOINCREMENT,
            fecha   TEXT    NOT NULL,       -- marca de tiempo
            nombre  TEXT    NOT NULL,       -- RIEGO_AUTO, ALERTA, ORDEN REGAR...
            humedad INTEGER,
            fuente  TEXT    NOT NULL
        );
        CREATE INDEX IF NOT EXISTS lecturas_fecha ON lecturas (fuente, fecha);
    """)
    return conexion


def ahora_texto():
    return datetime.now().strftime("%Y-%m-%d %H:%M:%S")


def guardar(sql, valores):
    with candado:
        base.execute(sql, valores)
        base.commit()


def consultar(sql, valores=()):
    with candado:
        return [dict(fila) for fila in base.execute(sql, valores)]


def guardar_evento(nombre, humedad=None):
    guardar("INSERT INTO eventos (fecha, nombre, humedad, fuente) VALUES (?, ?, ?, ?)",
            (ahora_texto(), nombre, humedad, fuente))


def procesar_linea(linea):
    """Interpreta una línea JSON del Arduino y la guarda.
    Devuelve True si era una lectura. Las líneas cortadas se descartan."""
    global ultimo_dato
    try:
        dato = json.loads(linea)
        if dato["tipo"] == "lectura":
            guardar("""INSERT INTO lecturas
                       (fecha, humedad, crudo, temperatura, umbral, regando, estado, fuente)
                       VALUES (?, ?, ?, ?, ?, ?, ?, ?)""",
                    (ahora_texto(), dato["hum"], dato["crudo"], dato["temp"],
                     dato["umbral"], dato["riego"], dato["estado"], fuente))
            ultimo_dato = time.time()
            return True
        if dato["tipo"] == "evento":
            guardar_evento(dato["nombre"], dato["hum"])
            print(f"  {ahora_texto()}  {dato['nombre']}  (humedad {dato['hum']} %)")
    except (ValueError, KeyError, TypeError):
        pass                    # Línea incompleta, normal al conectar
    return False


# =====================================================================
#  CONEXIÓN CON EL ARDUINO
# =====================================================================

def buscar_puerto(list_ports):
    """Devuelve el puerto donde parece estar el Arduino, o None."""
    for puerto in list_ports.comports():
        texto = f"{puerto.description} {puerto.manufacturer}".lower()
        if any(p in texto for p in ("arduino", "ch340", "usb serial", "usb-serial", "wch")):
            return puerto.device
    return None


def hilo_arduino(puerto_elegido):
    """Lee el puerto serie sin parar. Si se desconecta el cable, reintenta."""
    import serial
    from serial.tools import list_ports
    avisado = False
    while True:
        puerto = puerto_elegido or buscar_puerto(list_ports)
        if not puerto:
            if not avisado:
                print("  No encuentro el Arduino. Conectalo por USB; sigo buscando...")
                avisado = True
            time.sleep(2)
            continue
        try:
            with serial.Serial(puerto, VELOCIDAD_SERIE, timeout=2) as conexion:
                print(f"  Arduino conectado en {puerto}")
                avisado = False
                while True:
                    linea = conexion.readline().decode("utf-8", errors="ignore").strip()
                    # Las órdenes se mandan justo después de una lectura: en ese
                    # momento el Arduino está libre para escuchar.
                    if linea and procesar_linea(linea) and not ordenes.empty():
                        conexion.write((ordenes.get() + "\n").encode())
        except serial.SerialException as error:
            if not avisado:
                print(f"  No puedo usar {puerto}: {error}")
                print("  Cerrá el Monitor Serie del Arduino IDE si está abierto. Reintento...")
                avisado = True
            time.sleep(2)


# =====================================================================
#  MODO SIMULACIÓN (sin Arduino)
# =====================================================================

def hilo_simulacion():
    """Imita al Arduino: mismas reglas de riego y mismo formato JSON.
    La tierra se seca de a poco y se moja cuando riega. Todo lo que genera
    queda guardado con fuente = SIMULACION, separado de los datos reales."""
    humedad, umbral = 55.0, 40
    estado, inicio, automatico = "EN_ESPERA", 0.0, True

    def cambiar(nuevo):
        nonlocal estado, inicio
        if nuevo != estado:
            estado, inicio = nuevo, time.time()
            procesar_linea(json.dumps({"tipo": "evento", "nombre": nuevo, "hum": int(humedad)}))

    while True:
        # 1) Órdenes del dashboard
        while not ordenes.empty():
            orden = ordenes.get()
            if orden == "REGAR":
                cambiar("RIEGO_PC")
            elif orden == "PAUSA":
                automatico = False
                cambiar("PAUSADO")
            elif orden == "AUTO":
                automatico = True
            elif orden.startswith("UMBRAL "):
                umbral = int(orden[7:])

        # 2) La tierra: se moja al regar, se seca el resto del tiempo
        regando = estado.startswith("RIEGO")
        humedad += 1.6 if regando else -0.35
        humedad = max(0, min(100, humedad + random.uniform(-0.3, 0.3)))
        temperatura = float(random.choice((24, 25)))

        # 3) Mismas decisiones que el .ino
        if estado == "RIEGO_PC" and time.time() - inicio >= 5:
            cambiar("EN_ESPERA")
        elif estado == "RIEGO_AUTO" and humedad >= umbral + 5:
            cambiar("EN_ESPERA")
        elif estado == "PAUSADO" and automatico:
            cambiar("EN_ESPERA")
        elif estado == "EN_ESPERA" and not automatico:
            cambiar("PAUSADO")
        elif estado == "EN_ESPERA" and humedad < umbral:
            cambiar("RIEGO_AUTO")

        # 4) Enviar la lectura
        procesar_linea(json.dumps({
            "tipo": "lectura", "hum": int(humedad), "crudo": int(650 - 0.5 * humedad),
            "temp": temperatura, "umbral": umbral,
            "riego": int(estado.startswith("RIEGO")), "estado": estado}))
        time.sleep(1)


# =====================================================================
#  DASHBOARD (servidor web)
# =====================================================================

def orden_valida(orden):
    """Solo se aceptan las órdenes que el Arduino conoce."""
    if orden in ("REGAR", "PAUSA", "AUTO"):
        return True
    partes = orden.split(" ")
    return (len(partes) == 2 and partes[0] == "UMBRAL"
            and partes[1].isdecimal() and 10 <= int(partes[1]) <= 80)


def datos_dashboard(minutos):
    """Junta todo lo que muestra el dashboard, siempre leyendo la base."""
    desde = (datetime.now() - timedelta(minutes=minutos)).strftime("%Y-%m-%d %H:%M:%S")
    hoy = datetime.now().strftime("%Y-%m-%d 00:00:00")

    historial = consultar("""SELECT fecha, humedad, temperatura, umbral, regando
                             FROM lecturas WHERE fuente = ? AND fecha >= ?
                             ORDER BY id""", (fuente, desde))
    salto = max(1, len(historial) // 600)      # Como mucho 600 puntos por gráfico

    ultima = consultar("SELECT * FROM lecturas WHERE fuente = ? ORDER BY id DESC LIMIT 1", (fuente,))
    riegos = consultar("""SELECT COUNT(*) AS n FROM eventos
                          WHERE fuente = ? AND fecha >= ? AND nombre LIKE 'RIEGO%'""", (fuente, hoy))
    segundos = consultar("""SELECT COUNT(*) AS n FROM lecturas
                            WHERE fuente = ? AND fecha >= ? AND regando = 1""", (fuente, hoy))
    total = consultar("SELECT COUNT(*) AS n FROM lecturas WHERE fuente = ?", (fuente,))
    eventos = consultar("""SELECT fecha, nombre, humedad FROM eventos
                           WHERE fuente = ? ORDER BY id DESC LIMIT 12""", (fuente,))
    return {
        "fuente": fuente,
        "conectado": time.time() - ultimo_dato < SEGUNDOS_SIN_DATOS,
        "ultima": ultima[0] if ultima else None,
        "historial": historial[::salto],
        "eventos": eventos,
        "riegos_hoy": riegos[0]["n"],
        "segundos_hoy": segundos[0]["n"],      # Hay una lectura por segundo
        "total": total[0]["n"],
    }


def exportar_csv():
    """Todas las lecturas de la fuente actual, para abrir en Excel."""
    salida = io.StringIO()
    filas = csv.writer(salida, delimiter=";")
    columnas = ["fecha", "humedad", "crudo", "temperatura", "umbral", "regando", "estado", "fuente"]
    filas.writerow(columnas)
    for lectura in consultar("SELECT * FROM lecturas WHERE fuente = ? ORDER BY id", (fuente,)):
        filas.writerow([lectura[c] for c in columnas])
    return "﻿" + salida.getvalue()


class Servidor(BaseHTTPRequestHandler):
    """Responde los pedidos del navegador."""

    def responder(self, codigo, tipo, cuerpo, extra=None):
        datos = cuerpo.encode("utf-8")
        self.send_response(codigo)
        self.send_header("Content-Type", tipo + "; charset=utf-8")
        self.send_header("Content-Length", str(len(datos)))
        self.send_header("Cache-Control", "no-store")
        for nombre, valor in (extra or {}).items():
            self.send_header(nombre, valor)
        self.end_headers()
        self.wfile.write(datos)

    def do_GET(self):
        direccion = urlparse(self.path)
        if direccion.path == "/":
            self.responder(200, "text/html", PAGINA.read_text(encoding="utf-8"))
        elif direccion.path == "/api/datos":
            pedido = parse_qs(direccion.query).get("minutos", ["10"])[0]
            minutos = min(int(pedido), 10080) if pedido.isdecimal() else 10
            self.responder(200, "application/json", json.dumps(datos_dashboard(minutos)))
        elif direccion.path == "/api/exportar.csv":
            self.responder(200, "text/csv", exportar_csv(),
                           {"Content-Disposition": "attachment; filename=gota_lecturas.csv"})
        else:
            self.responder(404, "text/plain", "No existe")

    def do_POST(self):
        # Exigir JSON impide que otra página web mande órdenes al Arduino
        es_json = self.headers.get("Content-Type", "").startswith("application/json")
        if self.path != "/api/orden" or not es_json:
            self.responder(404, "text/plain", "No existe")
            return
        try:
            largo = min(int(self.headers.get("Content-Length", 0)), 200)
            orden = str(json.loads(self.rfile.read(largo))["orden"])
        except (ValueError, KeyError, TypeError):
            orden = ""
        if not orden_valida(orden):
            self.responder(400, "application/json", '{"error": "Orden no válida"}')
            return
        if time.time() - ultimo_dato >= SEGUNDOS_SIN_DATOS:
            self.responder(503, "application/json", '{"error": "El Arduino no está conectado"}')
            return
        ordenes.put(orden)
        guardar_evento("ORDEN " + orden)
        self.responder(200, "application/json", '{"ok": true}')

    def log_message(self, *args):
        pass                    # No llenar la consola con cada pedido


# =====================================================================
#  PROGRAMA PRINCIPAL
# =====================================================================

def main():
    global fuente, base
    argumentos = sys.argv[1:]
    print("\n  GOTA - Riego automático")

    if "--simular" in argumentos:
        fuente = "SIMULACION"
        tarea, parametros = hilo_simulacion, ()
        print("  MODO SIMULACIÓN: los datos son de prueba, no vienen de un Arduino")
    else:
        try:
            import serial  # noqa: F401  (solo para avisar a tiempo si falta)
        except ImportError:
            print("  Falta pyserial. Instalalo con:  pip install pyserial")
            print("  Para probar sin Arduino:        python gota.py --simular")
            return
        tarea, parametros = hilo_arduino, (argumentos[0] if argumentos else None,)

    base = abrir_base()
    threading.Thread(target=tarea, args=parametros, daemon=True).start()

    # 127.0.0.1: el dashboard se ve solo desde esta computadora
    servidor = ThreadingHTTPServer(("127.0.0.1", PUERTO_WEB), Servidor)
    print(f"  Dashboard: http://localhost:{PUERTO_WEB}")
    print("  Para cerrar: Ctrl + C\n")
    try:
        servidor.serve_forever()
    except KeyboardInterrupt:
        print("\n  Cerrado. Los datos quedaron guardados en gota.db")


if __name__ == "__main__":
    main()
