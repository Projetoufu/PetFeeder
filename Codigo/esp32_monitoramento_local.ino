#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <WebServer.h>
#include <math.h>

// =====================================
// CONFIGURACAO DO WIFI
// =====================================

const char* ssid = "SUA REDE";
const char* password = "SUA SENHA";

WebServer server(80);

// =====================================
// DISPLAY OLED
// =====================================

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64

#define OLED_SDA 21
#define OLED_SCL 22

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// =====================================
// PINOS ESP32
// =====================================

const int trigPin = 5;
const int echoPin = 18;

const int ledRed = 4;
const int ledYellow = 26;
const int ledGreen = 27;

#define LED_ON HIGH
#define LED_OFF LOW

const int botaoPin = 14;

// =====================================
// CONFIGURACOES (CALIBRE AQUI)
// =====================================

// Distancia do sensor ate o fundo com o pote VAZIO (cm)
const float DISTANCIA_MAX = 18.5;

// Distancia do sensor ate a racao com o pote CHEIO (cm)
const float DISTANCIA_MIN = 3.0;

const unsigned long INTERVALO_LEITURA = 200;

// =====================================
// VARIAVEIS DO SISTEMA
// =====================================

bool sistemaLigado = false;

unsigned long ultimaLeitura = 0;
unsigned long ultimoDebounce = 0;
unsigned long ultimaTentativaWiFi = 0;

bool botaoAnterior = HIGH;

float ultimaDistancia = DISTANCIA_MAX;
int ultimaPorcentagem = 0;

// =====================================
// APAGAR LEDS
// =====================================

void apagarLeds() {
  digitalWrite(ledRed, LED_OFF);
  digitalWrite(ledYellow, LED_OFF);
  digitalWrite(ledGreen, LED_OFF);
}

// =====================================
// APAGAR TUDO
// =====================================

void apagarTudo() {
  apagarLeds();
  display.clearDisplay();
  display.display();
  display.ssd1306_command(SSD1306_DISPLAYOFF);
}

// =====================================
// LIGAR TELA
// =====================================

void ligarTela() {
  display.ssd1306_command(SSD1306_DISPLAYON);
}

// =====================================
// LIGAR / DESLIGAR SISTEMA
// =====================================

void ligarSistema() {
  if (!sistemaLigado) {
    ligarTela();
    sistemaLigado = true;
    ultimaLeitura = 0;
    Serial.println("Sistema ligado!");
  }
}

void desligarSistema() {
  sistemaLigado = false;
  apagarTudo();
  Serial.println("Sistema desligado!");
}

// =====================================
// CALCULAR PORCENTAGEM DE RACAO
// 0% = pote vazio (DISTANCIA_MAX)
// 100% = pote cheio (DISTANCIA_MIN)
// =====================================

int calcularPorcentagem(float distance) {
  distance = constrain(distance, DISTANCIA_MIN, DISTANCIA_MAX);

  float pct = (DISTANCIA_MAX - distance) /
              (DISTANCIA_MAX - DISTANCIA_MIN) * 100.0;

  return (int)round(pct);
}

// =====================================
// MOSTRAR NO DISPLAY
// =====================================

void mostrarNoDisplay(int porcentagem, float distance) {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("Nivel da racao");

  display.setTextSize(3);
  display.setCursor(0, 16);
  display.print(porcentagem);
  display.print("%");

  display.setTextSize(1);
  display.setCursor(85, 0);
  display.print(distance, 1);
  display.print("cm");

  display.drawRect(0, 46, 128, 14, SSD1306_WHITE);

  int largura = map(porcentagem, 0, 100, 0, 124);
  display.fillRect(2, 48, largura, 10, SSD1306_WHITE);

  display.display();
}

// =====================================
// MEDIR DISTANCIA
// Retorna -1 se a leitura falhar (timeout)
// =====================================

float medirDistancia() {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);

  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);

  digitalWrite(trigPin, LOW);

  long duration = pulseIn(echoPin, HIGH, 30000);

  // Leitura falhou: nao tratar como pote vazio
  if (duration == 0) {
    return -1;
  }

  float distance = duration * 0.034 / 2.0;

  if (distance > DISTANCIA_MAX) {
    distance = DISTANCIA_MAX;
  }

  if (distance < 0) {
    distance = 0;
  }

  return distance;
}

// =====================================
// ATUALIZAR LEDS (usa a mesma porcentagem do display)
// Vazio 81-100% -> vermelho
// Vazio 51-80%  -> amarelo
// Vazio 0-50%   -> verde
// =====================================

void atualizarLeds(int porcentagem) {
  int vazio = 100 - porcentagem;  // 0 = cheio, 100 = vazio

  int ledAcender;

  if (vazio >= 81) {
    ledAcender = ledRed;
  } else if (vazio >= 51) {
    ledAcender = ledYellow;
  } else {
    ledAcender = ledGreen;
  }

  apagarLeds();
  digitalWrite(ledAcender, LED_ON);
}

// =====================================
// PAGINA WEB PETFEEDER
// =====================================

void paginaPrincipal() {

  String pagina = R"rawliteral(
<!DOCTYPE html>
<html lang="pt-BR">

<head>

<meta charset="UTF-8">

<meta name="viewport"
content="width=device-width, initial-scale=1.0">

<title>PetFeeder</title>

<style>

* {
  box-sizing: border-box;
}

body {
  margin: 0;
  padding: 20px;
  font-family: Arial, sans-serif;
  background: #f0f7f4;
  color: #263b35;
}

.container {
  max-width: 450px;
  margin: 30px auto;
  background: white;
  padding: 25px;
  border-radius: 20px;
  box-shadow: 0 5px 20px #0001;
  text-align: center;
}

h1 {
  color: #27966f;
  margin-bottom: 5px;
}

.subtitulo {
  color: #777;
  margin-bottom: 25px;
}

.status {
  padding: 15px;
  border-radius: 12px;
  background: #eeeeee;
  margin-bottom: 20px;
  font-weight: bold;
}

.ligado {
  background: #d8f5e5;
  color: #16834d;
}

.desligado {
  background: #ffe1e1;
  color: #c03939;
}

.nivel {
  font-size: 45px;
  font-weight: bold;
  color: #27966f;
  margin: 20px;
}

.barra {
  height: 15px;
  background: #e6e6e6;
  border-radius: 20px;
  overflow: hidden;
}

.progresso {
  height: 100%;
  width: 0%;
  background: #36b987;
  transition: width 0.3s;
}

button {
  width: 100%;
  padding: 17px;
  border: none;
  border-radius: 12px;
  color: white;
  font-size: 17px;
  font-weight: bold;
  margin-top: 15px;
  cursor: pointer;
}

.btn-ligar {
  background: #28a66f;
}

.btn-desligar {
  background: #e05252;
}

button:active {
  opacity: 0.8;
}

.info {
  margin-top: 25px;
  color: #777;
  font-size: 13px;
}

</style>

</head>

<body>

<div class="container">

  <h1>🐾 PetFeeder</h1>

  <p class="subtitulo">
    Controle inteligente de alimentacao
  </p>

  <div id="status" class="status desligado">
    Sistema desligado
  </div>

  <h3>Nivel de racao</h3>

  <div class="nivel">
    <span id="nivel">0</span>%
  </div>

  <div class="barra">
    <div id="progresso" class="progresso"></div>
  </div>

  <p>
    Distancia: <strong id="distancia">--</strong> cm
  </p>

  <button class="btn-ligar"
  onclick="comando('/ligar')">
    LIGAR SISTEMA
  </button>

  <button class="btn-desligar"
  onclick="comando('/desligar')">
    DESLIGAR SISTEMA
  </button>

  <div class="info">
    PetFeeder - Monitoramento via ESP32
    <br><br>
    Atualizacao automatica a cada segundo
  </div>

</div>

<script>

async function comando(endereco) {

  try {

    await fetch(endereco);

    atualizarStatus();

  } catch (erro) {

    alert("Nao foi possivel conectar ao ESP32.");

  }

}

async function atualizarStatus() {

  try {

    const resposta = await fetch('/status');

    const dados = await resposta.json();

    const status = document.getElementById('status');

    if (dados.ligado) {

      status.innerText = "Sistema ligado";

      status.className = "status ligado";

    } else {

      status.innerText = "Sistema desligado";

      status.className = "status desligado";

    }

    document.getElementById('nivel').innerText =
      dados.porcentagem;

    document.getElementById('distancia').innerText =
      dados.distancia.toFixed(1);

    document.getElementById('progresso').style.width =
      dados.porcentagem + "%";

  } catch (erro) {

    document.getElementById('status').innerText =
      "ESP32 desconectado";

    document.getElementById('status').className =
      "status desligado";

  }

}

setInterval(atualizarStatus, 1000);

atualizarStatus();

</script>

</body>
</html>
)rawliteral";

  server.send(200, "text/html; charset=utf-8", pagina);
}

// =====================================
// ENVIAR STATUS PARA O CELULAR
// =====================================

void enviarStatus() {
  String json = "{";

  json += "\"ligado\":";
  json += sistemaLigado ? "true" : "false";

  json += ",\"porcentagem\":";
  json += String(ultimaPorcentagem);

  json += ",\"distancia\":";
  json += String(ultimaDistancia, 1);

  json += "}";

  server.send(200, "application/json", json);
}

// =====================================
// CONFIGURAR SERVIDOR
// =====================================

void configurarServidor() {
  server.on("/", HTTP_GET, paginaPrincipal);

  server.on("/ligar", HTTP_GET, []() {
    ligarSistema();
    server.send(200, "text/plain", "Sistema ligado");
  });

  server.on("/desligar", HTTP_GET, []() {
    desligarSistema();
    server.send(200, "text/plain", "Sistema desligado");
  });

  server.on("/status", HTTP_GET, enviarStatus);

  server.begin();

  Serial.println("Servidor web iniciado!");
}

// =====================================
// SETUP
// =====================================

void setup() {

  Serial.begin(115200);

  Wire.begin(OLED_SDA, OLED_SCL);

  pinMode(trigPin, OUTPUT);
  pinMode(echoPin, INPUT);

  pinMode(ledRed, OUTPUT);
  pinMode(ledYellow, OUTPUT);
  pinMode(ledGreen, OUTPUT);

  apagarLeds();

  pinMode(botaoPin, INPUT_PULLUP);

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("Falha ao iniciar o OLED");
    while (true) {
      delay(1000);
    }
  }

  apagarTudo();

  // CONECTAR AO WIFI

  Serial.println();
  Serial.println("Conectando ao Wi-Fi...");

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);

  unsigned long inicioConexao = millis();

  while (WiFi.status() != WL_CONNECTED &&
         millis() - inicioConexao < 20000) {
    delay(500);
    Serial.print(".");
  }

  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("Wi-Fi conectado!");
    Serial.print("Endereco IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("Falha na conexao Wi-Fi.");
    Serial.println("Verifique nome e senha.");
  }

  configurarServidor();
}

// =====================================
// LOOP
// =====================================

void loop() {

  unsigned long agora = millis();

  // ATENDER COMANDOS DO CELULAR

  if (WiFi.status() == WL_CONNECTED) {

    server.handleClient();

  } else {

    if (agora - ultimaTentativaWiFi >= 10000) {
      ultimaTentativaWiFi = agora;
      Serial.println("Tentando reconectar ao Wi-Fi...");
      WiFi.reconnect();
    }

  }

  // BOTAO FISICO: LIGAR E DESLIGAR

  bool botaoAtual = digitalRead(botaoPin);

  if (botaoAtual != botaoAnterior &&
      (agora - ultimoDebounce) > 50) {

    ultimoDebounce = agora;
    botaoAnterior = botaoAtual;

    if (botaoAtual == LOW) {

      if (sistemaLigado) {
        desligarSistema();
      } else {
        ligarSistema();
      }

      Serial.println("Botao fisico apertado!");
    }

  }

  // SISTEMA LIGADO: MONITORAR CONTINUAMENTE

  if (sistemaLigado) {

    if (agora - ultimaLeitura >= INTERVALO_LEITURA) {

      ultimaLeitura = agora;

      float distance = medirDistancia();

      // Leitura invalida: ignora e mantem o ultimo valor
      if (distance < 0) {
        Serial.println("Leitura invalida do sensor (timeout).");
        return;
      }

      int porcentagem = calcularPorcentagem(distance);

      ultimaDistancia = distance;
      ultimaPorcentagem = porcentagem;

      Serial.print("Distancia: ");
      Serial.print(distance);
      Serial.print(" cm | Nivel: ");
      Serial.print(porcentagem);
      Serial.println("%");

      mostrarNoDisplay(porcentagem, distance);

      atualizarLeds(porcentagem);

    }

  }

}
