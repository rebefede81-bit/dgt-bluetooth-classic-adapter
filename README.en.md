[🇮🇹 Versione Italiana](README.md)

# DGT USB e-Board → Bluetooth Classic

DIY, **no-soldering** kit to turn a **DGT USB-connected** electronic chessboard into a
**DGT Bluetooth Classic** board (SPP serial profile), recognized by apps and programs that
support Bluetooth DGT boards.

> **Project status:** working and tested with a DGT USB board (FTDI chip), an ESP32-S3-DevKitC-1 (N16R8,
> two USB-C ports), an ESP32 DevKit with a WROOM-32U module (CP2102), ESP-IDF v5.5.6 on Windows 11, and
> the **MoveAPiece** Android app.

---

## Table of Contents

1. [How it works](#1-how-it-works)
2. [What works and what doesn't](#2-what-works-and-what-doesnt)
3. [Parts needed](#3-parts-needed)
4. [Wiring diagram](#4-wiring-diagram)
5. [Install software on your PC](#5-install-software-on-your-pc)
6. [Get the project](#6-get-the-project)
7. [Flash the ESP32 firmware (Bluetooth)](#7-flash-the-esp32-firmware-bluetooth)
8. [Flash the ESP32-S3 firmware (USB)](#8-flash-the-esp32-s3-firmware-usb)
9. [Assembly and first boot](#9-assembly-and-first-boot)
10. [Using the board](#10-using-the-board)
11. [Troubleshooting](#11-troubleshooting)
12. [Customization](#12-customization)
13. [Repository layout](#13-repository-layout)
14. [License, credits, and disclaimers](#14-license-credits-and-disclaimers)

---

## 1. How it works

The DGT USB board speaks **9600 baud serial** through a USB-to-serial chip (FTDI). Making it
Bluetooth requires two things a single chip cannot do together: act as a USB *host* and speak
Bluetooth Classic. That is why the kit uses **two boards**:
