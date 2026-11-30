// PetFeeder ESP32: motor por botão e por agenda + proteção de sobrecorrente
// + envio de eventos ao Firebase (aparecem no site)
//
// PINAGEM
//   Botão ........ GPIO4  e GND
//   Relé (IN) .... GPIO26
//   LED alarme ... GPIO27 (com resistor 220 ohms)
//   INA219 ....... SDA GPIO21 / SCL GPIO22  (barramento Wire)
//   DS3231 ....... SDA GPIO32 / SCL GPIO33  (barramento Wire1)

#include <Wire.h>
#include <Adafruit_INA219.h>
#include <RTClib.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>
#include <esp_system.h>

// ===== Wi-Fi e Firebase =====
const char* WIFI_SSID  = "SUA REDE";
const char* WIFI_SENHA = "SUA SENHA";
const String URL_BANCO = "https://petfeeder-ea890-default-rtdb.firebaseio.com";

// Fuso do Brasil (UTC-3) para a sincronização NTP do relógio
const long FUSO_SEG = -3 * 3600;

// ----- Pinos -----
const int PINO_BOTAO = 4;
const int PINO_RELE  = 26;
const int PINO_LED   = 27;

const int INA_SDA = 21;
const int INA_SCL = 22;
const int RTC_SDA = 32;
const int RTC_SCL = 33;

// ----- Motor e proteção -----
const unsigned long TEMPO_MOTOR = 5000;     // tempo de funcionamento (ms)
const float LIMITE_MA = 1000.0;             // corrente máxima (mA)
const unsigned long IGNORAR_PARTIDA = 400;  // ignora o pico de partida (ms)
const int LEITURAS_SEGUIDAS = 3;            // leituras acima do limite para disparar

const bool RELE_ATIVO_EM_HIGH = true;

// ----- Agendamento -----
struct Horario { int hora; int minuto; int segundo; };

const Horario AGENDA[] = {
  {7,  0,  0},   // 07:00:00
  {12, 0,  0},   // 12:00:00
  {19, 0,  0},   // 19:00:00
};
const int QTD_HORARIOS = sizeof(AGENDA) / sizeof(AGENDA[0]);

const int JANELA_SEG = 5;

// Agora o relógio é acertado automaticamente pela internet (NTP),
// então deixe false. Use true só se quiser forçar a hora da compilação.
const bool AJUSTAR_HORA = false;

Adafruit_INA219 ina219;
RTC_DS3231 rtc;

bool rtcOk = false;
bool inaOk = false;
bool motorLigado = false;
bool falha = false;
bool aguardandoSoltar = false;
bool botaoAnterior = HIGH;
bool ntpFeito = false;
unsigned long inicioMotor = 0;
unsigned long ultimaLeitura = 0;
unsigned long inicioFalhaBotao = 0;
unsigned long ultimaChecagemRTC = 0;
unsigned long ultimaTentativaNTP = 0;
uint32_t ultimoDisparo = 0;
int contadorAlta = 0;
int apertos = 0;

// =====================================================
//  ENVIO À NUVEM (em uma tarefa separada, no outro núcleo)
//  Assim o HTTP, que é lento, nunca atrasa a proteção
//  de sobrecorrente nem o controle do motor.
// =====================================================
struct Evento {
  bool ledLigado;
  int  apertos;
  char origem[16];   // "botao", "agenda", "fim", "sobrecorrente"
};

QueueHandle_t filaEventos;

void enviarEvento(bool ledLigado, const char* origem) {
  Evento ev;
  ev.ledLigado = ledLigado;
  ev.apertos = apertos;
  strncpy(ev.origem, origem, sizeof(ev.origem) - 1);
  ev.origem[sizeof(ev.origem) - 1] = '\0';
  xQueueSend(filaEventos, &ev, 0);   // não bloqueia; se a fila encher, descarta
}

void enviarParaNuvem(const Evento &ev) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[nuvem] Reconectando ao Wi-Fi...");
    WiFi.reconnect();
    unsigned long inicio = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - inicio < 10000) {
      vTaskDelay(250 / portTICK_PERIOD_MS);
    }
  }
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[nuvem] ERRO: sem Wi-Fi, evento nao enviado");
    return;
  }

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;

  String json = "{";
  json += "\"led\":\"" + String(ev.ledLigado ? "ligado" : "desligado") + "\",";
  json += "\"apertos\":" + String(ev.apertos) + ",";
  json += "\"origem\":\"" + String(ev.origem) + "\",";
  json += "\"hora\":{\".sv\":\"timestamp\"}";
  json += "}";

  Serial.print("[nuvem] Enviando: ");
  Serial.println(json);

  // Histórico
  if (http.begin(client, URL_BANCO + "/leituras.json")) {
    http.addHeader("Content-Type", "application/json");
    int codigo = http.POST(json);
    Serial.print("[nuvem] Historico - HTTP: ");
    Serial.println(codigo);
    http.end();
  } else {
    Serial.println("[nuvem] Erro ao iniciar conexao do historico");
  }

  // Estado atual
  if (http.begin(client, URL_BANCO + "/atual.json")) {
    http.addHeader("Content-Type", "application/json");
    int codigo = http.PUT(json);
    Serial.print("[nuvem] Atual - HTTP: ");
    Serial.println(codigo);
    http.end();
  } else {
    Serial.println("[nuvem] Erro ao iniciar conexao do estado atual");
  }
}

void tarefaNuvem(void *param) {
  Evento ev;
  for (;;) {
    if (xQueueReceive(filaEventos, &ev, portMAX_DELAY) == pdTRUE) {
      enviarParaNuvem(ev);
    }
  }
}

// =====================================================
//  Funções do motor / agenda
// =====================================================
void print2(int v) {
  if (v < 10) Serial.print('0');
  Serial.print(v);
}

void imprimirHora(const DateTime &t) {
  print2(t.hour());   Serial.print(':');
  print2(t.minute()); Serial.print(':');
  print2(t.second());
}

void ligarRele(bool ligar) {
  if (RELE_ATIVO_EM_HIGH) digitalWrite(PINO_RELE, ligar ? HIGH : LOW);
  else                    digitalWrite(PINO_RELE, ligar ? LOW : HIGH);
}

void iniciarMotor(const char* origem) {
  if (!inaOk || falha) {         // nunca liga sem proteção
    Serial.print("Motor NAO ligou: ");
    Serial.println(!inaOk ? "INA219 nao encontrado" : "sistema em falha (segure o botao 3 s para liberar)");
    return;
  }
  motorLigado = true;
  contadorAlta = 0;
  inicioMotor = millis();
  ligarRele(true);
  Serial.println("Motor LIGADO");

  if (strcmp(origem, "botao") == 0) apertos++;
  enviarEvento(true, origem);
}

void verificarAgenda() {
  if (!rtcOk) return;
  if (millis() - ultimaChecagemRTC < 200) return;
  ultimaChecagemRTC = millis();

  DateTime agora = rtc.now();

  for (int i = 0; i < QTD_HORARIOS; i++) {
    DateTime alvo(agora.year(), agora.month(), agora.day(),
                  AGENDA[i].hora, AGENDA[i].minuto, AGENDA[i].segundo);
    long diff = (long)agora.unixtime() - (long)alvo.unixtime();

    if (diff >= 0 && diff <= JANELA_SEG && alvo.unixtime() != ultimoDisparo) {
      ultimoDisparo = alvo.unixtime();

      Serial.print("Horario agendado: ");
      imprimirHora(alvo);
      Serial.print("  (agora: ");
      imprimirHora(agora);
      Serial.println(")");

      if (falha || !inaOk) {
        Serial.println("Agendamento ignorado: sistema em falha.");
        return;
      }
      if (motorLigado) {
        Serial.println("Agendamento ignorado: motor ja ligado.");
        return;
      }
      iniciarMotor("agenda");
      return;
    }
  }
}

// Acerta o DS3231 pela internet (uma vez por boot, quando o Wi-Fi estiver ok)
void sincronizarRelogioNTP() {
  if (ntpFeito || !rtcOk) return;
  if (WiFi.status() != WL_CONNECTED) return;
  if (millis() - ultimaTentativaNTP < 5000) return;
  ultimaTentativaNTP = millis();

  struct tm info;
  if (getLocalTime(&info, 0)) {   // 0 = não espera
    rtc.adjust(DateTime(info.tm_year + 1900, info.tm_mon + 1, info.tm_mday,
                        info.tm_hour, info.tm_min, info.tm_sec));
    ntpFeito = true;
    Serial.print("Relogio DS3231 acertado via NTP: ");
    imprimirHora(rtc.now());
    Serial.println();
  }
}

void setup() {
  Serial.begin(115200);
  Serial.print("Motivo do ultimo reset: ");
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  Serial.println("ligou na energia"); break;
    case ESP_RST_BROWNOUT: Serial.println("BROWNOUT (queda de tensao!)"); break;
    case ESP_RST_PANIC:    Serial.println("PANIC (erro no codigo)"); break;
    case ESP_RST_SW:       Serial.println("reset por software"); break;
    default:               Serial.println("outro"); break;
  }
  pinMode(PINO_BOTAO, INPUT_PULLUP);
  pinMode(PINO_RELE, OUTPUT);
  pinMode(PINO_LED, OUTPUT);
  ligarRele(false);
  digitalWrite(PINO_LED, LOW);

  Wire.begin(INA_SDA, INA_SCL);    // INA219
  Wire1.begin(RTC_SDA, RTC_SCL);   // DS3231

  if (!ina219.begin()) {
    Serial.println("INA219 nao encontrado! Verifique SDA(21)/SCL(22)/VCC/GND.");
    digitalWrite(PINO_LED, HIGH);
    inaOk = false;
    falha = true;
  } else {
    inaOk = true;
  }

  if (!rtc.begin(&Wire1)) {
    Serial.println("DS3231 nao encontrado! Verifique SDA(32)/SCL(33)/VCC/GND. Agendamento desativado (botao continua funcionando).");
  } else {
    rtcOk = true;
    if (AJUSTAR_HORA || rtc.lostPower()) {
      rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
      Serial.println("Hora ajustada pelo horario de compilacao.");
    }
    DateTime agora = rtc.now();
    Serial.print("Hora atual: ");
    imprimirHora(agora);
    Serial.println();
  }

  // Wi-Fi sem travar o setup: o motor e o botão funcionam mesmo sem internet
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_SENHA);
  configTime(FUSO_SEG, 0, "pool.ntp.org", "time.nist.gov");
  Serial.println("Conectando ao Wi-Fi em segundo plano...");

  // Fila + tarefa de envio no núcleo 0 (o loop() roda no núcleo 1)
  filaEventos = xQueueCreate(10, sizeof(Evento));
  xTaskCreatePinnedToCore(tarefaNuvem, "nuvem", 16384, NULL, 1, NULL, 0);
}

void loop() {
  bool botao = digitalRead(PINO_BOTAO);

  verificarAgenda();
  sincronizarRelogioNTP();

  if (falha) {
    // Em falha: segure o botão por 3 s para liberar (só se o INA219 existir).
    if (botao == LOW && inaOk) {
      if (inicioFalhaBotao == 0) inicioFalhaBotao = millis();
      if (millis() - inicioFalhaBotao >= 3000) {
        falha = false;
        digitalWrite(PINO_LED, LOW);
        inicioFalhaBotao = 0;
        aguardandoSoltar = true;
        Serial.println("Falha liberada. Solte o botao.");
      }
    } else {
      inicioFalhaBotao = 0;
    }
    botaoAnterior = botao;
    return;
  }

  if (aguardandoSoltar) {
    if (botao == HIGH) {
      aguardandoSoltar = false;
      botaoAnterior = HIGH;
    }
    return;
  }

  // Acionamento manual pelo botão
  if (botaoAnterior == HIGH && botao == LOW && !motorLigado) {
    delay(20);
    if (digitalRead(PINO_BOTAO) == LOW) {
      Serial.println("Botao pressionado");
      iniciarMotor("botao");
    }
  }
  botaoAnterior = botao;

  if (motorLigado) {
    if (millis() - ultimaLeitura >= 20) {
      ultimaLeitura = millis();
      float corrente = ina219.getCurrent_mA();
      Serial.print("Corrente (mA): ");
      Serial.println(corrente);

      if (millis() - inicioMotor > IGNORAR_PARTIDA) {
        if (corrente > LIMITE_MA) contadorAlta++;
        else contadorAlta = 0;

        if (contadorAlta >= LEITURAS_SEGUIDAS) {
          ligarRele(false);
          motorLigado = false;
          falha = true;
          digitalWrite(PINO_LED, HIGH);
          Serial.println("SOBRECORRENTE! Motor desligado.");
          enviarEvento(false, "sobrecorrente");
          return;
        }
      }
    }

    if (millis() - inicioMotor >= TEMPO_MOTOR) {
      ligarRele(false);
      motorLigado = false;
      Serial.println("Motor DESLIGADO");
      enviarEvento(false, "fim");
    }
  }
}
