# 💧 Gota: riego automático con Arduino

Gota mide la humedad de la tierra y riega solo cuando hace falta. Guarda cada lectura en una base de datos y muestra todo en un dashboard web, desde donde también se puede regar.

Examen final de **Integración Tecnológica** (Analista de Sistemas, Escuela Da Vinci). Autor: **Nicolás Nevach** ([GitHub](https://github.com/nicolasnevach), [LinkedIn](https://www.linkedin.com/in/nicolas-de-vicenzo-nevach-a0107227b/)).

Repositorio original: [niconevach/riego-automatico-arduino](https://github.com/niconevach/riego-automatico-arduino), mi cuenta secundaria.

![Dashboard en modo simulación](docs/dashboard.png)

## Qué hace

- Riega cuando la humedad baja del umbral (40 %, ajustable) y corta cuando la tierra se mojó.
- Si hace 30 °C o más, riega antes: suma 10 puntos al umbral.
- Si regó 60 segundos y la tierra sigue seca, corta y avisa que hay que revisar el tanque.
- Se puede regar a mano, con el pulsador o desde el dashboard.

## Cómo funciona

```
Sensores → Arduino UNO → USB (JSON) → gota.py → SQLite → Dashboard web
                ↑                         │
                └──────── órdenes ────────┘
```

| Carpeta | Contenido |
|---|---|
| `arduino/gota/` | Código del Arduino |
| `puente/` | Programa en Python: recibe los datos, los guarda y muestra el dashboard |
| `docs/` | Circuito en Fritzing y diagramas de flujo en Draw.io |

## Prototipo

![Montaje, motor regando y motor detenido](docs/prototipo.jpg)

Armado en clase. Izquierda: montaje. Centro: sensor seco, riega. Derecha: sensor húmedo, se detiene.

## Circuito

![Circuito](docs/circuito.png)

| Componente | Pin del Arduino |
|---|---|
| Sensor de humedad del suelo (AO) | A0 |
| DHT11 (datos) | 10 |
| LCD 16x2 I2C (SDA / SCL) | A4 / A5 |
| Driver ULN2003 (IN1 a IN4) | 3, 4, 5, 6 |
| LED verde / LED rojo (con 220 Ω) | 8 / 9 |
| Pulsador (a GND) | 2 |

El motor se alimenta con una fuente MB102 aparte. Su GND va unido al GND del Arduino.

## Cómo usarlo

**1. Arduino.** En el Arduino IDE instalar las bibliotecas *LiquidCrystal I2C* (Frank de Brabander) y *DHT sensor library* (Adafruit). Abrir `arduino/gota/gota.ino` y subirlo a un Arduino UNO.

**2. Computadora.** Hace falta Python 3.9 o más nuevo.

```
pip install pyserial
cd puente
python gota.py
```

Abrir http://localhost:8000. En Windows alcanza con doble clic en `iniciar_con_arduino.bat`.

**Sin Arduino:** `python gota.py --simular` genera datos de prueba. No hay que instalar nada y el dashboard avisa que es una simulación.

> El Monitor Serie del Arduino IDE tiene que estar cerrado: el puerto lo puede usar un solo programa a la vez.

## Calibrar el sensor

El dashboard muestra el **valor crudo**. Anotarlo con el sensor al aire y en un vaso de agua, y ajustar `VALOR_SECO` y `VALOR_MOJADO` en el `.ino`. En el prototipo el sensor dio 667 al aire y 575 mojado, y quedaron en 650 y 600.

## Versiones

1. `riego_automatico.ino`: segundo parcial, simulado en Tinkercad con relé y TMP36.
2. `arduino/gota/gota.ino`: versión final, para los componentes reales. Sin `delay()`, con comunicación con la PC, base de datos y dashboard.
