# 🐾 PetGate BLE — Coleira Inteligente com ESP32

Sistema de monitoramento direcional de portão via **BLE (Bluetooth Low Energy)** para detectar se o cachorro **saiu pelo portão (fugiu)** ou **entrou novamente em casa**, com interface web de parametrização e alertas em tempo real via **Telegram** e **WhatsApp**.

> [!WARNING]
> **Status do Projeto — Somente Testes em Bancada**
>
> Até o momento, **todos os testes foram realizados exclusivamente em bancada** (distância aproximada de **1 metro** entre as âncoras).
> **Ainda é necessário realizar os testes em campo** (quintal real com ~6 metros entre a Âncora 1 e o portão, portão metálico/obstáculos, coleira vestida no pet e validação de bateria em uso contínuo) para calibração definitiva dos limiares de RSSI e ajustes finais de autonomia.

---

## 🧭 Como Funciona

Toda a comunicação entre os três microcontroladores é feita **100% via BLE** (`NimBLE-Arduino`), usando um protocolo binário leve com `Company ID 0xC01E` e verificação CRC-8:

```mermaid
flowchart LR
    C3["Coleira (ESP32-C3 Super Mini)<br/>BLE Beacon (+9 dBm)"]
    A2["Ancora 2 - Portao (ESP32-WROOM-32)<br/>Somente BLE (Scan + Relay)"]
    A1["Ancora 1 - Quintal (ESP32-WROOM-32)<br/>Wi-Fi + BLE + FSM + Web UI"]
    APP["Navegador / Telegram / WhatsApp"]

    C3 -- "BLE 0x01 (Beacon)" --> A1
    C3 -- "BLE 0x01 (Beacon)" --> A2
    A2 -- "BLE 0x02 (RSSI A2 + Heartbeat)" --> A1
    A1 -- "BLE 0x03 (Sync Config + Heartbeat)" --> A2
    A1 <-- "Wi-Fi HTTP / HTTPS" --> APP
```

### Lógica Direcional (Trajetória entre Âncoras)

O algoritmo combina **filtro de Mediana (3 amostras) + EMA**, **histerese por âncora** e **rastreamento de trajetória direcional** usando apenas pacotes frescos (`< 1,8 s`):

| Caminho Percorrido | Trajetória | Comportamento quando o sinal some |
| :--- | :---: | :--- |
| **Âncora 1 → Âncora 2 → sumiu** | `A1 → A2` | 🚨 **ALERTA: CACHORRO FUGIU!** (`FORA_FUGIU` + envia Telegram/WhatsApp) |
| **Âncora 2 → Âncora 1 → sumiu** | `A2 → A1` | 🏠 **DENTRO DE CASA (SEM SINAL)** (`DENTRO_QUINTAL` — **não** dispara fuga) |
| **Âncora 1 → Âncora 2 → Âncora 1** | `A2 → A1` | ✅ Saída abortada (cão apenas foi ao portão e voltou para dentro) |
| **Fora → Âncora 2 → Âncora 1** | `A2 → A1` | ✅ **RETORNO CONFIRMADO** (`DENTRO_QUINTAL` + envia aviso de entrada) |

---

## 🔧 Modelos dos Microcontroladores

| Papel | Modelo do Microcontrolador | Chip / Arquitetura | Conectividade Usada | Porta (PlatformIO) | LED Onboard |
| :--- | :--- | :--- | :--- | :---: | :--- |
| **Âncora 1** (Quintal / Master) | **ESP32-WROOM-32** *(DevKit 30/38 pinos)* | ESP32-D0WD-V3 Dual-Core Xtensa LX6 @ 240 MHz, 320 KB RAM, 4 MB Flash | **Wi-Fi 2.4 GHz + BLE 4.2** | `COM19` | **D2 (GPIO 2) sempre ligado** |
| **Âncora 2** (Portão / Satélite) | **ESP32-WROOM-32** *(DevKit 30/38 pinos)* | ESP32-D0WD-V3 Dual-Core Xtensa LX6 @ 240 MHz, 320 KB RAM, 4 MB Flash | **Somente BLE 4.2** *(Wi-Fi desligado)* | `COM15` | **D2 piscando lento** = sem conexão com A1<br/>**D2 piscando rápido** = conectado à A1 |
| **Coleira** (Tag Móvel) | **ESP32-C3 Super Mini** *(antena cerâmica SMD)* | ESP32-C3 Single-Core RISC-V @ 160 MHz, 320 KB RAM, 4 MB Flash | **Somente BLE 5.0** *(Beacon `+9 dBm`)* | `COM10` | **GPIO 8** *(ativo LOW)*: pisca breve a cada 2 s |

> [!NOTE]
> **Observação medida em bancada sobre o ESP32-C3 Super Mini:** a antena cerâmica compacta da placa C3 Super Mini apresenta atenuação significativamente maior (~15 dB) em comparação à antena PCB do ESP32-WROOM-32. Por isso, a coleira foi configurada com potência BLE padrão de **`+9 dBm`** (`TX=9`).

---

## 🖥️ Telas da Interface Web (Hospedada na Âncora 1)

A Âncora 1 hospeda uma interface web local (100% embarcada em Flash, sem dependência de CDNs externos) acessível pelo IP da rede ou por `http://coleira.local`.

### 1. Painel ao Vivo (Status FSM, RSSI, Trajetória e Gráfico EMA)
![Painel Principal da Âncora 1](docs/images/tela-painel.png)

### 2. Parametrização RSSI (Presets 1 m / 6 m, Histerese e Calibração Assistida)
![Parametrização RSSI](docs/images/tela-rssi.png)

### 3. Configuração de Alertas (Telegram Bot e WhatsApp CallMeBot / Webhook)
![Alertas Telegram e WhatsApp](docs/images/tela-alertas.png)

### 4. Debug / Log em Tempo Real (com Exportação CSV para Análise em Campo)
![Console de Debug e Logs](docs/images/tela-debug.png)

> 📄 Também há um relatório interativo com simulador de quintal em [docs/relatorio-coleira-ble.html](docs/relatorio-coleira-ble.html).

---

## 🔋 Consumo do ESP32-C3 Super Mini e Cálculo de Bateria

Para dimensionar uma **bateria LiPo 3,7 V pequena** na coleira, consideramos **85% de capacidade útil** (margem de segurança para corte de proteção da célula LiPo em ~3,3 V e perdas do regulador):

$$\text{Autonomia (horas)} = \frac{\text{Capacidade da Bateria (mAh)} \times 0{,}85}{\text{Consumo Médio (mA)}}$$

### Cenários de Consumo do ESP32-C3 Super Mini (BLE Beacon `+9 dBm`)

| Modo de Operação | Consumo Médio Estimado | Características |
| :--- | :---: | :--- |
| **1. Firmware Atual (Bancada — Ativo)** | **~35 mA** *(28–40 mA)* | CPU 160 MHz sempre ativa, beacon a cada 200 ms sem sleep, regulador LDO padrão da placa e USB CDC habilitada para depuração. |
| **2. Otimizado para Campo (Light / Modem Sleep)** | **~4,0 mA** *(2,5–6 mA)* | CPU em 80 MHz, BLE Modem/Light Sleep entre beacons de 300 ms, LED desativado e LDO externo de baixíssimo consumo quiescente (ex.: MCP1700 / HT7333). |
| **3. Ultra-Baixo Consumo (Deep Sleep Cíclico)** | **~1,2 mA** *(0,8–1,8 mA)* | Acorda a cada 500 ms–1 s, emite rajada curta de 3 pacotes BLE e volta ao Deep Sleep *(pequeno aumento de latência na detecção)*. |

### Tabela de Autonomia Estimada com Baterias LiPo 3,7 V Pequenas

| Bateria LiPo 3,7 V | Peso Aprox. | Capacidade Útil (85%) | Firmware Atual (~35 mA) | Light Sleep (~4 mA) | Deep Sleep Cíclico (~1,2 mA) |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **150 mAh** *(ultra compacta — cães mini)* | ~3,5 g | 128 mAh | **~3,6 horas** | **~32 horas** (~1,3 dias) | **~4,4 dias** |
| **300 mAh** *(pequena — leve na coleira)* | ~6,5 g | 255 mAh | **~7,3 horas** | **~64 horas** (~2,6 dias) | **~8,8 dias** |
| **500 mAh** *(recomendada — melhor equilíbrio)* | ~10 g | 425 mAh | **~12,1 horas** | **~106 horas** (~4,4 dias) | **~14,7 dias** |
| **800 mAh** *(média — cães médio/grande porte)* | ~16 g | 680 mAh | **~19,4 horas** | **~170 horas** (~7,1 dias) | **~23,6 dias** |

### Dicas de Hardware para a Bateria na Coleira
- **Carregamento e proteção:** utilize módulo **TP4056 com proteção (CI DW01A)** ajustando a corrente de carga para `≤ 0,5C` (ex.: resistor `Rprog` de `4,7 kΩ` → `~250 mA` para bateria de 500 mAh).
- **Regulador de tensão eficiente:** alimente o pino **`3V3`** usando um LDO de baixo *dropout* e baixa corrente quiescente (**MCP1700-3302E** ou **HT7333-A**, `Iq < 3 µA`), evitando alimentar o pino `5V` com conversores boost que desperdiçam energia em standby.
- **Estabilidade de RF:** adicione um capacitor de **100 µF** + **100 nF** próximos ao `3V3`/`GND` do ESP32-C3 para suportar os picos de corrente (~180–220 mA) das rajadas BLE em `+9 dBm`.
- **Posicionamento físico:** fixe a coleira na **lateral ou parte superior do pescoço** do cachorro dentro de um case plástico vedado (o corpo do cão atenua 10–15 dB em 2,4 GHz).

---

## 📁 Estrutura do Repositório

```text
coleira-ble-esp32/
├── platformio.ini                   # 3 ambientes: ancora1 (COM19), ancora2 (COM15), coleira (COM10)
├── .gitignore                       # Ignora .pio/, logs, CSVs e arquivos de segredos
├── README.md                        # Esta documentação
├── docs/
│   ├── relatorio-coleira-ble.html   # Relatório técnico interativo + simulador de quintal
│   └── images/                      # Capturas de tela da interface web da Âncora 1
├── lib/
│   └── PetGateProtocol/src/
│       └── PetGateProtocol.h        # Structs BLE (0xC01E), CRC-8, hash FNV-1a, filtro Mediana+EMA
└── src/
    ├── ancora1/
    │   ├── main.cpp                 # Master: Wi-Fi+AP, NimBLE passivo, FSM direcional, WebServer, NVS
    │   ├── alerts.h                 # Fila FreeRTOS assíncrona para Telegram e WhatsApp
    │   └── web_ui.h                 # Interface web embarcada em PROGMEM
    ├── ancora2/
    │   └── main.cpp                 # Satélite: somente BLE, relay RSSI A2, LED lento/rápido
    └── coleira/
        └── main.cpp                 # ESP32-C3 Super Mini: BLE Beacon + comandos seriais
```

---

## 🚀 Como Compilar e Gravar (PlatformIO)

```powershell
# Compilar os 3 ambientes
pio run

# Gravar cada microcontrolador na respectiva porta COM
pio run -e ancora1 -t upload   # ESP32 WROOM (COM19)
pio run -e ancora2 -t upload   # ESP32 WROOM (COM15)
pio run -e coleira -t upload   # ESP32-C3 Super Mini (COM10)
```

### Comandos Seriais da Coleira (`COM10`, 115200 baud)
```text
STATUS          # Exibe nome BLE, hash, MAC e potência TX atual
NAME=Mimosa     # Altera o nome BLE da coleira e salva na NVS
TX=9            # Ajusta potência BLE (-12, -9, -6, -3, 0, 3, 6 ou 9 dBm)
```

### Primeira Configuração da Âncora 1 (`COM19`)
1. Ao ligar sem Wi-Fi salvo, o LED **D2** acende fixo e surge o Wi-Fi **`Coleira-Ancora1`** (senha `12345678`).
2. Acesse **`http://192.168.4.1`**, vá na aba **Rede (Wi-Fi)** e salve o SSID e a senha da sua rede 2.4 GHz.
3. Após conectar, acesse pelo IP exibido no roteador/serial ou por **`http://coleira.local`**.
4. Configure o **Telegram** (`@BotFather` + `@userinfobot`) ou **WhatsApp** (`CallMeBot` ou `Webhook`) na aba **Alertas** e clique em **Testar**.

---

## ✅ Próximos Passos (Testes em Campo Pendentes)

- [ ] Instalar a **Âncora 1** na área interna/quintal e a **Âncora 2** próxima ao portão (~6 metros de distância) em caixa plástica IP65 afastada 3–5 cm de partes metálicas.
- [ ] Aplicar o **Preset Quintal (6 m)** na aba **Parametrização RSSI** e usar **Capturar Perto A1 / A2** caminhando com a coleira na altura do pet.
- [ ] Exportar o **CSV** da aba **Debug / Log** em 4 cenários reais: saída pelo portão, retorno ao quintal, cão cheirando o portão sem sair e cão entrando para o fundo de casa.
- [ ] Implementar modo **Light Sleep / Deep Sleep** no firmware do ESP32-C3 e medir o consumo real em bancada com multímetro/PPK2 junto à bateria LiPo escolhida.
