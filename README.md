[🇬🇧 Read in English](README.en.md)
# DGT USB e-Board → Bluetooth Classic

Kit fai-da-te, **senza saldature**, per trasformare una scacchiera elettronica **DGT con collegamento USB**
in una scacchiera **DGT Bluetooth Classic** (profilo seriale SPP), riconosciuta da app e programmi che
supportano le DGT Bluetooth.

> **Stato del progetto:** funzionante e provato con una DGT USB (chip FTDI), un ESP32-S3-DevKitC-1 (N16R8,
> due porte USB-C), un ESP32 DevKit con modulo WROOM-32U (CP2102), ESP-IDF v5.5.6 su Windows 11 e
> l'app Android **MoveAPiece**.
### Foto del prototipo

![Prototipo 1](docs/p1.jpg)
![Prototipo 2](docs/p2.jpg)
![Prototipo 3](docs/p3.jpg)
---

## Indice

1. [Come funziona](#1-come-funziona)
2. [Cosa funziona e cosa no](#2-cosa-funziona-e-cosa-no)
3. [Materiale necessario](#3-materiale-necessario)
4. [Schema dei collegamenti](#4-schema-dei-collegamenti)
5. [Installare il software sul PC](#5-installare-il-software-sul-pc)
6. [Scaricare il progetto](#6-scaricare-il-progetto)
7. [Caricare il firmware sull'ESP32 (Bluetooth)](#7-caricare-il-firmware-sullesp32-bluetooth)
8. [Caricare il firmware sull'ESP32-S3 (USB)](#8-caricare-il-firmware-sullesp32-s3-usb)
9. [Assemblaggio e primo avvio](#9-assemblaggio-e-primo-avvio)
10. [Usare la scacchiera](#10-usare-la-scacchiera)
11. [Risoluzione dei problemi](#11-risoluzione-dei-problemi)
12. [Personalizzazioni](#12-personalizzazioni)
13. [Struttura del repository](#13-struttura-del-repository)
14. [Licenza, crediti e avvertenze](#14-licenza-crediti-e-avvertenze)

---

## 1. Come funziona

La DGT USB parla una **seriale a 9600 baud** attraverso un chip USB-seriale (FTDI). Per renderla
Bluetooth servono due cose che un solo chip non sa fare insieme: fare da *host* USB e parlare
Bluetooth Classic. Per questo il kit usa **due schede**:

```
 DGT USB  ──USB──►  ESP32-S3  ──UART──►  ESP32 classico  ──Bluetooth SPP──►  tablet / PC
 (scacchiera)       (host USB)  ◄──────  (ponte Bluetooth) ◄──────────────
```

| Scheda | Cosa fa |
|---|---|
| **ESP32-S3** | Fa da host USB: riconosce la DGT, apre la sua porta seriale e inoltra ogni byte, nei due sensi, su una UART. |
| **ESP32 classico** | Riceve i byte dalla UART e li manda sul canale Bluetooth SPP, e viceversa. Si presenta come `DGT_BT_12345`. |

I dati passano **senza modifiche**: l'app vede la stessa seriale che vedrebbe collegando la DGT al PC.
L'ESP32-S3 serve perché ha l'USB host ma non ha il Bluetooth Classic; l'ESP32 classico ha il Bluetooth Classic ma non l'USB host.

## 2. Cosa funziona e cosa no

| Dispositivo | Funziona? | Note |
|---|---|---|
| Android | ✅ | Provato con MoveAPiece. Associare `DGT_BT_12345` dalle impostazioni Bluetooth. |
| Windows | ✅ (porta COM) | Il Bluetooth SPP compare come porta COM virtuale (vedi [§10](#10-usare-la-scacchiera)). |
| iPhone / iPad | ❌ | iOS non permette il Bluetooth Classic generico. Servirebbe un adattatore BLE (non incluso). |

- Si può collegare **un solo dispositivo Bluetooth alla volta**.
- Il kit è pensato per le **DGT con interfaccia USB**; non per le DGT con porta seriale RS-232 o già Bluetooth.

## 3. Materiale necessario

| Quantità | Componente | Note |
|---|---|---|
| 1 | Scacchiera **DGT con USB** | Provata con chip FTDI. CP210x e CH34x sono supportati dal firmware ma non provati. |
| 1 | **ESP32-S3** con **due porte USB-C** (es. ESP32-S3-DevKitC-1 o cloni) | Serve la porta *USB nativa (OTG)* per la DGT e la porta *UART/COM* per caricare il firmware. |
| 1 | **ESP32 classico** con chip ESP32 (DevKit a 38 pin) | Deve essere l'ESP32 originale, **non** S2/S3/C3: solo lui ha il Bluetooth Classic. Se il modulo è un **"32U"** serve un'**antenna esterna** collegata al connettore u.FL. |
| 1 | **Cavo OTG a Y** (USB-C OTG con alimentazione) | Collega insieme DGT e alimentazione alla porta nativa dell'S3. |
| 1 | **Power bank** con due uscite USB (oppure due caricatori da 5 V) | Alimenta le due schede e la DGT. |
| 2 | Cavi **USB-C dati** (non solo ricarica) | Uno per caricare il firmware, uno per l'alimentazione dell'ESP32 classico. |
| 3 | Cavetti **Dupont femmina-femmina** | GND, TX, RX tra le due schede. |
| (opz.) | Scatola per elettronica | Il progetto funziona anche a schede libere. |

Non servono saldatore, breadboard né convertitori di livello: le due schede lavorano a 3,3 V.

## 4. Schema dei collegamenti

![Schema dei collegamenti](docs/schema_collegamenti.jpg)

*I colori dei fili sono indicativi: contano i pin.*

| ESP32-S3 | ESP32 classico | Funzione |
|---|---|---|
| **GPIO17** (TX) | **GPIO16** (RX2) | dati dalla DGT verso il Bluetooth |
| **GPIO18** (RX) | **GPIO17** (TX2) | comandi dall'app verso la DGT |
| **GND** | **GND** | massa comune (indispensabile) |

La regola è quella delle seriali: **TX di una scheda va all'RX dell'altra**.

**Alimentazione**
- ESP32-S3: dal power bank, attraverso il **cavo OTG a Y**, nella porta USB **nativa** (quella dell'OTG); la DGT si collega al ramo dati del cavo Y.
- ESP32 classico: dal power bank con un secondo cavo USB-C, nella sua porta USB.
- **Non collegare il pin 5V di una scheda all'altra.** Il pin `5V` / `5Vin` delle DevKit è pensato come ingresso: l'S3 non alimenta l'altra scheda da lì. Ogni scheda ha il suo cavo USB.

## 5. Installare il software sul PC

Serve **ESP-IDF v5.5.x** (la serie 5.5). Non usare la 6.0: il progetto usa il componente USB di ESP-IDF 5.x.

### Windows 11
1. Scarica l'**ESP-IDF Tools Installer** dalla pagina *Get Started* di `docs.espressif.com` (sezione Windows).
2. Avvialo e, quando chiede la versione, scegli **v5.5.x**. Lascia le opzioni predefinite. L'installazione scarica diversi componenti e richiede internet.
3. Al termine trovi nel menu Start un collegamento come **"ESP-IDF 5.5 PowerShell"** (o "CMD"): è il **terminale ESP-IDF**, una finestra con tutti gli strumenti già pronti. Tutti i comandi di questa guida vanno scritti lì.
4. Verifica: nel terminale scrivi `idf.py --version`. Deve rispondere con `ESP-IDF v5.5…`.

### Linux / macOS
Segui la guida ufficiale *Get Started* di ESP-IDF per la tua piattaforma e poi usa gli stessi comandi `idf.py` (dopo aver caricato l'ambiente con `. ./export.sh`). Questo kit è stato provato solo su Windows.

> Mettilo in un percorso **corto e senza spazi**, per esempio `C:\dev\`. Percorsi lunghi o con spazi possono dare errori in compilazione.

## 6. Scaricare il progetto

Con Git:
```
cd C:\dev
git clone https://github.com/rebefede81-bit/dgt-bluetooth-classic-adapter.git
cd dgt-bluetooth-classic-adapter
```
Oppure scarica lo ZIP da GitHub (*Code → Download ZIP*) ed estrailo in `C:\dev\`.

### Trova le porte COM delle schede
Collega una scheda al PC con il cavo USB-C (sulla porta **UART/COM**, non su quella OTG nativa) e scrivi nel terminale ESP-IDF:
```
[System.IO.Ports.SerialPort]::GetPortNames()
```
Compare un elenco come `COM3 COM8`. Per sapere quale è la tua scheda, scollegala, rilancia il comando e vedi quale porta sparisce. Nel seguito `COMx` è la porta da sostituire con la tua.

## 7. Caricare il firmware sull'ESP32 (Bluetooth)

1. Collega l'**ESP32 classico** al PC con il cavo USB-C. **Scollega il resto** (nessun filo con l'S3, nessun power bank).
2. Nel terminale ESP-IDF:
```
cd C:\dev\dgt-bluetooth-classic-adapter\esp32_spp
idf.py set-target esp32
idf.py -p COMx flash monitor
```
3. Se resta fermo su `Connecting...`, tieni premuto il tasto **BOOT** della scheda e rilascialo appena inizia la scrittura.
4. Alla fine, nel monitor devono comparire queste righe:
```
I (…) DGT_SPP: In attesa di connessione come "DGT_BT_12345"
I (…) DGT_SPP: Indirizzo Bluetooth: xx:xx:xx:xx:xx:xx
```
5. Per uscire dal monitor premi `Ctrl+]`.

> La prima compilazione dura qualche minuto. Se esce un errore al caricamento (non alla compilazione), controlla di aver indicato la porta giusta con `-p`.

## 8. Caricare il firmware sull'ESP32-S3 (USB)

1. Collega l'**ESP32-S3** al PC con il cavo sulla porta **UART/COM**. Cavo Y, DGT e power bank restano **scollegati**.
2. Nel terminale ESP-IDF:
```
cd C:\dev\dgt-bluetooth-classic-adapter\s3_usb_uart
idf.py set-target esp32s3
idf.py -p COMx flash monitor
```
   Il primo build scarica da internet i driver USB (CDC-ACM, FTDI, CP210x, CH34x) e il driver del LED: serve la connessione e ci vogliono alcuni minuti.
3. Nel monitor devi vedere:
```
I (…) DGT_USB_UART_Bridge: DGT USB -> UART Bridge - versione 2.0-uart
I (…) DGT_USB_UART_Bridge: UART1: TX=GPIO17 RX=GPIO18 115200 baud
```
   Senza la DGT collegata il LED RGB della scheda lampeggia in **rosso** e il monitor ripete ogni 30 secondi un messaggio di diagnosi USB: è normale.

> La parte USB host di questo firmware deriva da Chessconnect DGTBLE 1.9 (vedi [§14](#14-licenza-crediti-e-avvertenze)). Qui il collegamento Bluetooth (BLE) originale è sostituito da un invio dei dati sulla UART.

## 9. Assemblaggio e primo avvio

1. **Scollega tutto dal PC.**
2. Collega i **3 cavetti Dupont** tra le due schede come nella [tabella](#4-schema-dei-collegamenti): GND-GND, GPIO17(S3)→GPIO16(ESP32), GPIO18(S3)←GPIO17(ESP32).
3. Collega il **cavo OTG a Y** alla porta **USB nativa** dell'S3, e alla DGT e al power bank.
4. Collega l'**ESP32 classico** al power bank con il suo cavo USB-C.
5. Accendi il power bank.

**LED dell'ESP32-S3**

| LED | Significato |
|---|---|
| Rosso lampeggiante | Nessuna DGT rilevata |
| Arancione lampeggiante | Dispositivo USB presente ma non ancora aperto |
| **Verde fisso** | **DGT riconosciuta e pronta** |

Se il LED non diventa verde vai al [§11](#11-risoluzione-dei-problemi).

## 10. Usare la scacchiera

### Android (provato con MoveAPiece)
1. Impostazioni → Bluetooth → cerca nuovi dispositivi → **`DGT_BT_12345`** → associa (non chiede PIN).
2. Nell'app scegli la scacchiera **DGT Bluetooth**: l'app elenca i dispositivi già associati il cui nome inizia per `DGT_BT`.
3. Muovi un pezzo: l'app deve registrare la mossa.

L'app **non cerca** nuovi dispositivi: vede solo quelli già associati, perciò l'associazione dalle impostazioni è obbligatoria.

### Windows (porta COM virtuale)
1. **Impostazioni → Bluetooth e dispositivi → Dispositivi → Impostazioni dispositivo**: imposta *Rilevamento dispositivi Bluetooth* su **Avanzate** (altrimenti Windows non mostra l'ESP32).
2. **Aggiungi dispositivo → Bluetooth** e seleziona `DGT_BT_12345`.
3. In *Altre impostazioni Bluetooth → Porte COM* cerca una porta **In uscita** associata a `DGT_BT_12345` (es. `COM6`). Se non c'è, clicca *Aggiungi → In uscita* e scegli il dispositivo.
4. Nel programma di scacchi seleziona la scacchiera DGT e quella porta COM. Velocità: **9600**.

Prova rapida con un monitor seriale (per esempio quello dell'Arduino IDE): porta COM scelta, 9600 baud, nessuna fine riga. Scrivendo `D` e premendo invio la DGT inizia a mandare le mosse, che compaiono come caratteri illeggibili quando sposti un pezzo.

## 11. Risoluzione dei problemi

### La DGT non viene riconosciuta (LED rosso/arancione, S3)
| Messaggio nel monitor dell'S3 | Probabile causa |
|---|---|
| `no device ever seen on the ESP's USB data lines` | Cavo nella porta sbagliata (serve la porta USB **nativa/OTG**), cavo solo di ricarica, oppure la DGT non riceve i 5 V. |
| `device attached (full-speed D+ pull-up)` poi `CHECK_SHORT_DEV_DESC FAILED` / `Root port reset failed` / `attached … then lost` | **Collegamento instabile**: cavo Y non inserito bene, cavo difettoso o alimentazione che cala. Nel prototipo originale era un cavo inserito male. |

Prove, una alla volta: reinserisci tutti i connettori a fondo; prova un altro cavo Y; prova un altro power bank o un caricatore da muro; aspetta 10 secondi dopo aver acceso la DGT prima di collegare il cavo Y all'S3; prova con una chiavetta USB al posto della DGT per capire se il problema è la scheda o la DGT.

### Non riesco a caricare il firmware
- `Connecting...` che non finisce: tieni premuto **BOOT** all'avvio del caricamento, e controlla che il cavo sia un cavo **dati**.
- La porta COM non compare: cambia cavo; se compare un dispositivo sconosciuto in Gestione dispositivi serve il driver del chip USB-seriale (CP210x o CH340/CH343, scritto sulla scheda).
- `FAILED: CMakeFiles/flash` senza altro: manca la porta, lancia il comando con `-p COMx`.
- Errori di compilazione: verifica la versione (`idf.py --version`) e prova `idf.py fullclean` e poi di nuovo `idf.py build`.

### Bluetooth
- **Il dispositivo non compare sul PC**: imposta *Rilevamento dispositivi Bluetooth* su **Avanzate** (§10); riavvia l'ESP32.
- **Non compare su iPhone/iPad**: è normale, iOS non supporta questo tipo di Bluetooth.
- **Si associa ma l'app non lo trova**: il nome deve iniziare per `DGT_BT` (è già così); riassocia il dispositivo e riapri l'app.
- **Portata scarsa**: se il modulo è "32U" collega un'antenna esterna al connettore u.FL.

### L'app si collega ma le mosse non arrivano
Si scopre dove si ferma il dato guardando i due monitor (collega al PC una scheda alla volta, mentre l'altra resta alimentata dal power bank):

| Dove | Cosa devi vedere | Se manca |
|---|---|---|
| Monitor **ESP32-S3** | righe `To USB:` quando l'app si collega, e `From USB:` quando muovi un pezzo | `To USB` assente: i comandi non arrivano all'S3, controlla i fili GPIO17/GPIO18. `From USB` assente: la DGT non risponde. |
| Monitor **ESP32 classico** | righe `APP->S3` quando l'app si collega, e `S3->UART` quando muovi un pezzo | `S3->UART` assente: il dato non arriva all'ESP32, controlla il filo S3 GPIO17 → ESP32 GPIO16 e il GND. `APP->S3` assente: il Bluetooth non sta passando dati. |

Le righe `8e 00 05 …` che compaiono quando sposti un pezzo sono i messaggi di aggiornamento delle caselle della DGT.

### Il sistema si spegne da solo
Alcuni power bank si spengono quando il consumo è basso: usa un modello con modalità "bassa corrente" o un caricatore da muro.

## 12. Personalizzazioni

| Cosa | Dove |
|---|---|
| Nome Bluetooth (deve iniziare per `DGT_BT`) | `esp32_spp/main/main.c` → `BT_NAME` |
| Pin UART dell'ESP32 classico | `esp32_spp/main/main.c` → `BRIDGE_RX_GPIO`, `BRIDGE_TX_GPIO` |
| Pin UART dell'ESP32-S3 | `s3_usb_uart/main/cc_bridge.h` → `BRIDGE_UART_TX_GPIO`, `BRIDGE_UART_RX_GPIO` |
| Velocità tra le due schede (115200 baud) | `BRIDGE_BAUD` / `BRIDGE_UART_BAUD`: deve essere uguale nei due progetti |
| Messaggi di diagnosi sull'ESP32 classico | `BRIDGE_HEXDUMP` a `0` per spegnerli |

Dopo ogni modifica ricompila e ricarica la scheda interessata. Evita per l'S3 i pin 19 e 20 (USB nativa), 35-37 (memoria) e 43/44 (console).

## 13. Struttura del repository

```
dgt-bluetooth-classic-adapter/
├── README.md                  questa guida
├── LICENSE
├── docs/
│   └── schema_collegamenti.jpg
├── esp32_spp/                 firmware ESP32 classico: ponte UART <-> Bluetooth SPP
│   ├── CMakeLists.txt
│   ├── sdkconfig.defaults
│   └── main/main.c
├── s3_usb_uart/               firmware ESP32-S3: host USB -> UART
│   ├── CMakeLists.txt
│   ├── sdkconfig.defaults
│   └── main/
│       ├── main.c, cc_bridge.c, cc_bridge.h     ponte USB <-> UART
│       ├── cc_dgt_usb.c                         host USB e driver (da Chessconnect)
│       ├── cc_board_led.c, cc_board_led.h       LED di stato (da Chessconnect)
│       ├── Kconfig.projbuild
│       ├── CMakeLists.txt
│       └── idf_component.yml                    dipendenze scaricate al primo build
```

## 14. Licenza, crediti e avvertenze

- **Licenza:** i file scritti per questo progetto sono sotto licenza **MIT** (vedi `LICENSE`).
- **Crediti, Chessconnect:** i file `cc_dgt_usb.c`, `cc_board_led.c`, `cc_board_led.h` e `Kconfig.projbuild` di `s3_usb_uart/main/` derivano dal firmware **Chessconnect DGTBLE 1.9** (parte USB host e LED). Non sono coperti dalla licenza MIT di questo repository.
- **App:** testato con **MoveAPiece** (Android), che ha il supporto per le DGT Bluetooth.
- **Marchi:** *DGT* è un marchio registrato di DGT Projects. Questo progetto non è affiliato né approvato da DGT Projects; il nome `DGT_BT_…` serve solo per la compatibilità con le app.
- **Garanzia e rischi:** si usa a proprio rischio. Il kit non modifica la scacchiera, ma usare alimentatori o cavi non adatti può danneggiare le schede o la DGT.
