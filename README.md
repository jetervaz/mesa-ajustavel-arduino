# Mesa Ajustável — Controlador Arduino

Controle de uma **mesa de trabalho com altura ajustável** (sentar/em pé) usando um
**Arduino UNO + Ethernet Shield (W5100)**. O Arduino aciona dois relés que substituem
os botões pulsantes originais da mesa (um sentido para **subir**, outro para **descer**)
e disponibiliza uma **interface web** na rede local.

Na página web (e pelo teclado) há dois jeitos de controlar:

- **Pulsante ("segurar")** — a mesa se move só enquanto você segura o botão. É o
  comportamento dos botões físicos originais.
- **Trava ("clico pra ligar / clico pra parar")** — a mesa se move até você mandar parar.

## Como funciona

O motor da mesa continua sendo acionado exatamente como antes — pelos mesmos botões
pulsantes. O que fazemos é ligar **um relé em paralelo com cada botão**: quando o relé
fecha, é como se o botão correspondente estivesse pressionado.

```
[ Arduino UNO ]                    [ Botões / acionamento da mesa ]
  D2 ──► IN1 ┐                       botão SUBIR  ─┐
             ├─ Módulo Relé (2 canais)             ├─ (relé em paralelo com o botão)
  D3 ──► IN2 ┘   NA/COM ─────────────► botão DESCER ─┘
  5V ──► VCC
  GND ─► GND
```

> Cada relé é ligado em **paralelo com o botão físico** correspondente (contatos
> COM + NA — normalmente aberto). Assim os botões manuais continuam funcionando
> normalmente, e o Arduino é só uma segunda forma de "apertar" o botão.

## Hardware

- Arduino UNO
- Ethernet Shield W5100 (o padrão do Arduino)
- Módulo relé de 2 canais
- A mesa com seus botões pulsantes de subir/descer

### Pinos usados

| Função        | Pino Arduino |
|---------------|--------------|
| Relé SUBIR    | D2           |
| Relé DESCER   | D3           |
| Ethernet (shield) | D10, D11, D12, D13 (SPI) + D4 (SD) |

Os pinos D2 e D3 foram escolhidos porque o Ethernet Shield ocupa D4 e D10–D13.

### Módulo relé aciona em nível ALTO ou BAIXO?

A maioria dos módulos relé baratos **aciona em nível BAIXO** (o relé fecha quando a
entrada vai a `LOW`). O firmware assume isso por padrão. Se o seu módulo for do tipo
que aciona em nível ALTO, mude no topo do sketch:

```c
const uint8_t RELAY_ACTIVE_LOW = 0;  // 1 = aciona em LOW (padrão) | 0 = aciona em HIGH
```

## Segurança

Controlar um motor pela rede exige alguns cuidados que já estão no firmware:

- **Intertravamento (interlock):** os dois relés nunca são ligados ao mesmo tempo.
  Ao inverter o sentido há uma pausa de segurança (`DIR_DEAD_TIME_MS`, 300 ms).
- **Deadman switch (modo pulsante):** o navegador manda um *ping* a cada 250 ms
  enquanto o botão está pressionado. Se o Arduino ficar `HOLD_TIMEOUT_MS` (700 ms)
  sem receber ping — rede caiu, aba perdeu o foco, `mouseup` se perdeu — ele
  **desliga o motor sozinho**.
- **Corte absoluto por tempo:** o motor nunca fica ligado por mais de `MAX_RUN_MS`
  (30 s), mesmo no modo trava. Ajuste conforme o curso total da sua mesa.
- No boot, os relés começam **desligados**.

> ⚠️ Isto controla um motor de verdade. Confira o fim de curso da sua mesa (a maioria
> tem batente/limite mecânico interno) e ajuste `MAX_RUN_MS` para um valor seguro.
> Teste primeiro com o motor desconectado, olhando os LEDs dos relés.

## Instalação

1. Abra `desk_controller/desk_controller.ino` na Arduino IDE.
2. Ajuste, se precisar, no topo do arquivo: pinos, `RELAY_ACTIVE_LOW`, tempos de
   segurança e `mac[]`.
3. Envie para o Arduino UNO (com o Ethernet Shield encaixado e cabo de rede ligado).
4. Abra o **Monitor Serial** (9600 baud) — ele mostra o IP obtido, ex.:
   `Mesa pronta. Acesse: http://192.168.1.42`
5. Abra esse endereço no navegador de qualquer aparelho da rede.

Por padrão o IP é obtido por **DHCP**. Se o DHCP falhar, usa o IP de reserva
`fallbackIp` (ajuste para a sua rede).

## Controles

**Na página web:**

- **SUBIR / DESCER (segurar)** — botões grandes; movem enquanto pressionados (mouse ou toque).
- **Subir (trava) / Descer (trava)** — clique para ligar, clique de novo (ou PARAR) para parar.
- **PARAR** — para tudo.

**Teclado:**

| Tecla              | Ação                         |
|--------------------|------------------------------|
| `↑` ou `W`         | Sobe enquanto segurar        |
| `↓` ou `S`         | Desce enquanto segurar       |
| `Espaço` ou `Esc`  | Para                         |

## API HTTP

| Rota          | Método | Ação                                   |
|---------------|--------|----------------------------------------|
| `/`           | GET    | Página de controle (HTML)              |
| `/hold/up`    | GET    | Ping do modo pulsante — subir          |
| `/hold/down`  | GET    | Ping do modo pulsante — descer         |
| `/latch/up`   | GET    | Liga trava subindo                     |
| `/latch/down` | GET    | Liga trava descendo                    |
| `/stop`       | GET    | Para                                   |
| `/status`     | GET    | Estado atual em JSON                   |

Exemplo de `/status`:

```json
{"dir":"up","mode":"hold","runMs":1234}
```

## Licença

MIT — veja [LICENSE](LICENSE).
