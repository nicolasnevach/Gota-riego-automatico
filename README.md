# 💧 Gota — Sistema de riego automático con Arduino

Sistema de riego automático con monitoreo de temperatura. Proyecto individual del segundo parcial de la materia **Integración Tecnológica** (Analista de Sistemas, Escuela Da Vinci).

> Repositorio original: [niconevach/riego-automatico-arduino](https://github.com/niconevach/riego-automatico-arduino) (mi cuenta secundaria de GitHub).

## ¿Qué hace?

- Lee la **humedad del suelo** y la **temperatura ambiente**.
- Si la tierra está seca, activa la **bomba de agua** (motor) mediante un **relé**.
- Si hace calor (30 °C o más), riega antes: sube el umbral de humedad del 40 % al 50 %.
- Muestra humedad, temperatura y estado de la bomba en una **pantalla LCD 16x2**.
- **LED verde:** tierra húmeda. **LED rojo:** tierra seca, regando.
- **Pulsador:** riego manual mientras se mantiene presionado.

## Componentes

Arduino UNO · sensor de humedad del suelo · sensor de temperatura TMP36 · relé con transistor · motor (bomba) · LCD 16x2 · 2 LEDs · pulsador · protoboard

## Desarrollo

1. Simulación y pruebas del circuito en **Tinkercad**.
2. Armado del **prototipo físico** con los componentes reales.

## Tecnologías

Arduino · C++ · librería LiquidCrystal · Tinkercad

## Autor

**Nicolás Nevach** · [GitHub](https://github.com/nicolasnevach) · [LinkedIn](https://www.linkedin.com/in/nicolas-de-vicenzo-nevach-a0107227b/)
