// =====================================================================
//  GOTA - SISTEMA DE RIEGO AUTOMÁTICO
//  Examen Final - Integración Tecnológica - Escuela Da Vinci
//  Autor: Nicolás Nevach
//
//  QUÉ HACE
//  - Mide la humedad de la tierra y la temperatura del ambiente.
//  - Si la tierra está seca, riega sola. Si hace calor, riega antes.
//  - Si regó 60 segundos seguidos y la tierra sigue seca, corta y avisa
//    (tanque vacío, manguera suelta o sensor fuera de la tierra).
//  - Se puede regar a mano con el pulsador o desde la computadora.
//  - Cada 1 segundo manda los datos por USB en formato JSON. Un programa
//    en Python (puente/gota.py) los guarda en una base de datos SQLite.
//
//  IMPORTANTE: el programa no usa delay(). Cada tarea mira el reloj de la
//  placa (millis) y se ejecuta solo cuando le toca. Así el motor gira, el
//  pulsador responde y los datos se envían sin que una tarea frene a otra.
//
//  CONEXIONES (Arduino UNO R3)
//    A0         Sensor de humedad del suelo (salida AO)
//    A4 / A5    LCD 16x2 con módulo I2C (SDA / SCL)
//    2          Pulsador (la otra pata va a GND)
//    3, 4, 5, 6 Driver ULN2003 (IN1, IN2, IN3, IN4)
//    8          LED verde (con resistencia de 220 ohm)
//    9          LED rojo  (con resistencia de 220 ohm)
//    10         Sensor de temperatura DHT11 (salida de datos)
// =====================================================================


// ---------------------------------------------------------------------
//  1) LIBRERÍAS
// ---------------------------------------------------------------------
#include <Wire.h>               // Comunicación I2C (viene con el IDE)
#include <LiquidCrystal_I2C.h>  // Pantalla LCD por I2C (Frank de Brabander)
#include <DHT.h>                // Sensor DHT11 (Adafruit)


// ---------------------------------------------------------------------
//  2) PINES
// ---------------------------------------------------------------------
const int PIN_HUMEDAD   = A0;
const int PIN_PULSADOR  = 2;
const int PIN_LED_VERDE = 8;
const int PIN_LED_ROJO  = 9;
const int PIN_DHT       = 10;
const int PINES_MOTOR[4] = {3, 4, 5, 6};   // IN1, IN2, IN3, IN4


// ---------------------------------------------------------------------
//  3) CONFIGURACIÓN (lo que se puede ajustar)
// ---------------------------------------------------------------------
// Calibración del sensor de suelo. Este sensor da un número ALTO con la
// tierra seca y BAJO con la tierra mojada. Para calibrar, mirar el valor
// "crudo" con el sensor al aire y después en un vaso de agua.
// En el prototipo dio 667 al aire y 575 mojado. Los límites se pusieron un
// poco adentro de esos valores para llegar seguro a 0 % y a 100 %.
const int VALOR_SECO   = 650;
const int VALOR_MOJADO = 600;

const int   UMBRAL_INICIAL  = 40;    // Riega por debajo de este % de humedad
const int   EXTRA_POR_CALOR = 10;    // Puntos que se suman al umbral con calor
const float TEMP_CALOR      = 30.0;  // Desde esta temperatura se considera calor
const int   MARGEN          = 5;     // Sigue regando hasta umbral + margen

// Tiempos en milisegundos
const unsigned long CADA_SENSORES = 200;    // Leer la humedad del suelo
const unsigned long CADA_DHT      = 2000;   // El DHT11 no admite leer más seguido
const unsigned long CADA_PANTALLA = 500;    // Refrescar el LCD
const unsigned long CADA_ENVIO    = 1000;   // Mandar datos a la PC
const unsigned long CADA_PASO     = 2;      // Velocidad del motor
const unsigned long CADA_PARPADEO = 300;    // Parpadeo del LED en alerta
const unsigned long TIEMPO_REBOTE = 30;     // Filtro de rebote del pulsador
const unsigned long RIEGO_REMOTO  = 5000;   // Duración del riego pedido desde la PC
const unsigned long RIEGO_MAXIMO  = 60000;  // Corte de seguridad del riego automático


// ---------------------------------------------------------------------
//  4) OBJETOS Y VARIABLES
// ---------------------------------------------------------------------
LiquidCrystal_I2C lcd(0x27, 16, 2);  // Si la pantalla queda vacía, probar 0x3F
DHT dht(PIN_DHT, DHT11);

// Estados posibles del sistema. Siempre está en uno solo de ellos.
enum Estado {
  EN_ESPERA,      // Tierra bien, motor apagado
  RIEGO_AUTO,     // Tierra seca, riega solo
  RIEGO_MANUAL,   // Alguien aprieta el pulsador
  RIEGO_PC,       // Riego pedido desde el dashboard
  PAUSADO,        // El riego automático se apagó desde el dashboard
  ALERTA          // Regó el máximo permitido y la tierra sigue seca
};
Estado estado = EN_ESPERA;

int   humedadCruda = 0;                // Lectura directa del sensor (0 a 1023)
int   humedad      = 0;                // Humedad de la tierra en % (0 a 100)
float temperatura  = NAN;              // °C. NAN significa "sin dato"
int   umbralBase   = UMBRAL_INICIAL;   // Se puede cambiar desde el dashboard
bool  autoHabilitado = true;           // false = pausado desde el dashboard

unsigned long inicioRiego = 0;         // Momento en que empezó el riego actual

// Última vez que se ejecutó cada tarea
unsigned long ultimoSensor = 0, ultimoDht = 0, ultimaPantalla = 0;
unsigned long ultimoEnvio = 0, ultimoPaso = 0, ultimoParpadeo = 0;

// Secuencia de medio paso del motor 28BYJ-48: qué bobinas se prenden
const byte SECUENCIA[8] = {
  B0001, B0011, B0010, B0110, B0100, B1100, B1000, B1001
};
int pasoActual = 0;

// Texto que va llegando desde la PC
char comando[16];
byte largoComando = 0;


// =====================================================================
//  SETUP: se ejecuta una sola vez al encender
// =====================================================================
void setup() {
  Serial.begin(9600);

  // Salidas
  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_ROJO, OUTPUT);
  for (int i = 0; i < 4; i++) {
    pinMode(PINES_MOTOR[i], OUTPUT);
  }
  apagarMotor();   // Por seguridad, arranca sin regar

  // El pulsador usa la resistencia interna: suelto = HIGH, apretado = LOW
  pinMode(PIN_PULSADOR, INPUT_PULLUP);

  // Sensores y pantalla
  dht.begin();
  lcd.init();
  lcd.backlight();

  // Primera lectura, para no decidir con valores en cero
  leerHumedad();
  enviarEvento("INICIO");
}


// =====================================================================
//  LOOP: se repite todo el tiempo, sin detenerse nunca
// =====================================================================
void loop() {
  unsigned long ahora = millis();

  // 1) Escuchar a la PC
  leerComandos();

  // 2) Leer los sensores, cada uno a su ritmo
  if (ahora - ultimoSensor >= CADA_SENSORES) {
    ultimoSensor = ahora;
    leerHumedad();
  }
  if (ahora - ultimoDht >= CADA_DHT) {
    ultimoDht = ahora;
    temperatura = dht.readTemperature();   // Devuelve NAN si falla
  }

  // 3) Decidir qué hacer
  decidirEstado();

  // 4) Actuar: motor y LEDs
  if (estaRegando() && ahora - ultimoPaso >= CADA_PASO) {
    ultimoPaso = ahora;
    girarMotor();
  }
  actualizarLeds();

  // 5) Informar: pantalla y PC
  if (ahora - ultimaPantalla >= CADA_PANTALLA) {
    ultimaPantalla = ahora;
    mostrarEnLCD();
  }
  if (ahora - ultimoEnvio >= CADA_ENVIO) {
    ultimoEnvio = ahora;
    enviarDatos();
  }
}


// =====================================================================
//  FUNCIONES: SENSORES
// =====================================================================

// Lee el sensor de suelo y lo convierte a porcentaje.
// Promedia 5 lecturas para que el número no salte.
void leerHumedad() {
  int suma = 0;
  for (int i = 0; i < 5; i++) {
    suma += analogRead(PIN_HUMEDAD);
  }
  humedadCruda = suma / 5;
  int porcentaje = map(humedadCruda, VALOR_SECO, VALOR_MOJADO, 0, 100);
  humedad = constrain(porcentaje, 0, 100);
}

// Devuelve true si el pulsador está apretado.
// Ignora los rebotes: el cambio vale solo si dura más de TIEMPO_REBOTE.
bool pulsadorApretado() {
  static bool estable = false;
  static bool anterior = false;
  static unsigned long momentoCambio = 0;

  bool lectura = (digitalRead(PIN_PULSADOR) == LOW);
  if (lectura != anterior) {
    anterior = lectura;
    momentoCambio = millis();
  }
  if (millis() - momentoCambio >= TIEMPO_REBOTE) {
    estable = lectura;
  }
  return estable;
}


// =====================================================================
//  FUNCIONES: DECISIÓN
// =====================================================================

// Umbral que se usa en este momento. Con calor la tierra se seca más
// rápido, entonces se riega antes (umbral más alto).
int umbralActual() {
  if (!isnan(temperatura) && temperatura >= TEMP_CALOR) {
    return umbralBase + EXTRA_POR_CALOR;
  }
  return umbralBase;
}

// Devuelve true si en el estado actual el motor tiene que girar.
bool estaRegando() {
  return estado == RIEGO_AUTO || estado == RIEGO_MANUAL || estado == RIEGO_PC;
}

// Corazón del sistema: elige el estado según el pulsador, la humedad y el reloj.
void decidirEstado() {

  // Prioridad 1: el pulsador manda siempre
  if (pulsadorApretado()) {
    cambiarEstado(RIEGO_MANUAL);
    return;
  }

  bool tierraSeca   = humedad < umbralActual();
  bool tierraMojada = humedad >= umbralActual() + MARGEN;
  unsigned long tiempoRegando = millis() - inicioRiego;

  switch (estado) {

    case EN_ESPERA:
      if (!autoHabilitado) {
        cambiarEstado(PAUSADO);
      } else if (tierraSeca) {
        cambiarEstado(RIEGO_AUTO);    // Empieza a regar
      }
      break;

    case RIEGO_AUTO:
      if (tierraMojada) {
        cambiarEstado(EN_ESPERA);     // La tierra ya tiene agua suficiente
      } else if (tiempoRegando >= RIEGO_MAXIMO) {
        cambiarEstado(ALERTA);        // Regó mucho y sigue seca: algo falla
      }
      break;

    case RIEGO_MANUAL:                // Soltaron el pulsador
      cambiarEstado(EN_ESPERA);
      break;

    case RIEGO_PC:                    // Terminó el tiempo pedido desde la PC
      if (tiempoRegando >= RIEGO_REMOTO) {
        cambiarEstado(EN_ESPERA);
      }
      break;

    case PAUSADO:
      if (autoHabilitado) {
        cambiarEstado(EN_ESPERA);
      }
      break;

    case ALERTA:                      // Sale sola cuando la tierra se moja
      if (tierraMojada) {
        cambiarEstado(EN_ESPERA);
      }
      break;
  }
}

// Pasa a un estado nuevo y avisa a la PC, solo si realmente cambió.
void cambiarEstado(Estado nuevo) {
  if (nuevo == estado) {
    return;
  }
  estado = nuevo;
  if (estaRegando()) {
    inicioRiego = millis();
  } else {
    apagarMotor();
  }
  enviarEvento(nombreEstado());
}

// Nombre del estado actual, para mandarlo a la PC.
const char* nombreEstado() {
  switch (estado) {
    case RIEGO_AUTO:   return "RIEGO_AUTO";
    case RIEGO_MANUAL: return "RIEGO_MANUAL";
    case RIEGO_PC:     return "RIEGO_PC";
    case PAUSADO:      return "PAUSADO";
    case ALERTA:       return "ALERTA";
    default:           return "EN_ESPERA";
  }
}


// =====================================================================
//  FUNCIONES: ACTUADORES
// =====================================================================

// Avanza el motor un solo medio paso. Se llama muchas veces por segundo.
void girarMotor() {
  pasoActual = (pasoActual + 1) % 8;
  for (int i = 0; i < 4; i++) {
    digitalWrite(PINES_MOTOR[i], bitRead(SECUENCIA[pasoActual], i));
  }
}

// Corta la corriente de las 4 bobinas: el motor no gasta ni se calienta.
void apagarMotor() {
  for (int i = 0; i < 4; i++) {
    digitalWrite(PINES_MOTOR[i], LOW);
  }
}

// Verde = todo bien. Rojo = regando. Rojo parpadeando = alerta.
void actualizarLeds() {
  static bool parpadeo = false;

  if (estado == ALERTA) {
    if (millis() - ultimoParpadeo >= CADA_PARPADEO) {
      ultimoParpadeo = millis();
      parpadeo = !parpadeo;
    }
    digitalWrite(PIN_LED_ROJO, parpadeo);
    digitalWrite(PIN_LED_VERDE, LOW);
  } else {
    digitalWrite(PIN_LED_ROJO, estaRegando());
    digitalWrite(PIN_LED_VERDE, !estaRegando());
  }
}

// Fila 1: humedad y temperatura. Fila 2: qué está haciendo.
// Cada fila ocupa siempre 16 letras, así no quedan restos del texto anterior.
void mostrarEnLCD() {
  char fila[17];
  if (isnan(temperatura)) {
    snprintf(fila, sizeof(fila), "H:%3d%%  T: -- C ", humedad);
  } else {
    snprintf(fila, sizeof(fila), "H:%3d%%  T:%3d C ", humedad, (int)round(temperatura));
  }
  lcd.setCursor(0, 0);
  lcd.print(fila);

  lcd.setCursor(0, 1);
  switch (estado) {
    case RIEGO_AUTO:   lcd.print(F("Regando...      ")); break;
    case RIEGO_MANUAL: lcd.print(F("Riego manual    ")); break;
    case RIEGO_PC:     lcd.print(F("Riego desde PC  ")); break;
    case PAUSADO:      lcd.print(F("Riego en pausa  ")); break;
    case ALERTA:       lcd.print(F("Revisar tanque! ")); break;
    default:           lcd.print(F("Tierra OK       ")); break;
  }
}


// =====================================================================
//  FUNCIONES: COMUNICACIÓN CON LA PC
// =====================================================================

// Manda una lectura completa en una línea JSON, por ejemplo:
// {"tipo":"lectura","hum":52,"crudo":624,"temp":24.0,"umbral":40,"riego":0,"estado":"EN_ESPERA"}
void enviarDatos() {
  Serial.print(F("{\"tipo\":\"lectura\",\"hum\":"));
  Serial.print(humedad);
  Serial.print(F(",\"crudo\":"));
  Serial.print(humedadCruda);
  Serial.print(F(",\"temp\":"));
  if (isnan(temperatura)) {
    Serial.print(F("null"));          // Sin dato: el sensor no respondió
  } else {
    Serial.print(temperatura, 1);
  }
  Serial.print(F(",\"umbral\":"));
  Serial.print(umbralActual());
  Serial.print(F(",\"riego\":"));
  Serial.print(estaRegando() ? 1 : 0);
  Serial.print(F(",\"estado\":\""));
  Serial.print(nombreEstado());
  Serial.println(F("\"}"));
}

// Avisa en el momento en que algo cambió (empezó a regar, alerta, etc.).
void enviarEvento(const char* nombre) {
  Serial.print(F("{\"tipo\":\"evento\",\"nombre\":\""));
  Serial.print(nombre);
  Serial.print(F("\",\"hum\":"));
  Serial.print(humedad);
  Serial.println(F("}"));
}

// Junta letra por letra lo que manda la PC. Al llegar el fin de línea, ejecuta.
void leerComandos() {
  while (Serial.available() > 0) {
    char letra = Serial.read();
    if (letra == '\n') {
      comando[largoComando] = '\0';
      ejecutarComando();
      largoComando = 0;
    } else if (letra != '\r' && largoComando < sizeof(comando) - 1) {
      comando[largoComando++] = letra;
    }
  }
}

// Órdenes posibles: REGAR, PAUSA, AUTO y UMBRAL seguido de un número.
void ejecutarComando() {
  if (strcmp(comando, "REGAR") == 0) {
    cambiarEstado(RIEGO_PC);
  } else if (strcmp(comando, "PAUSA") == 0) {
    autoHabilitado = false;          // Corta el riego y no vuelve a regar solo
    cambiarEstado(PAUSADO);
  } else if (strcmp(comando, "AUTO") == 0) {
    autoHabilitado = true;
    if (estado == ALERTA) {
      cambiarEstado(EN_ESPERA);      // "Ya lo revisé": vuelve a intentar
    }
  } else if (strncmp(comando, "UMBRAL ", 7) == 0) {
    umbralBase = constrain(atoi(comando + 7), 10, 80);
  }
}
