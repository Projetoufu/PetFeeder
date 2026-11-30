# PetFeeder — Alimentador Automático Inteligente

Projeto final da disciplina **Programação Procedimental (FEELT31201 — UFU)**, desenvolvido com dois microcontroladores ESP32 em linguagem C/C++, sensores, atuação eletromecânica e integração em nuvem com Firebase e interface web em tempo real.

## Integrantes
- Giovanni Cotrim
- Guilherme Oliveira
- João Corso
- Kauan Moura
- Leticia Santos

**Docente:** Augusto Wohlgemuth Fleury

---

## Estrutura do Repositório
- `/Codigo` — Códigos-fonte em C/C++ dos microcontroladores ESP32 e arquivos da interface web (`HTML`, `CSS`, `JS`).
- `/Fotos` — Registros fotográficos da montagem mecânica, eletrônica e do protótipo finalizado.
- `/Videos` — Demonstrações práticas de funcionamento do alimentador.

---

## Funcionalidades Principais
- **Acionamento Programado e Manual:** Agendamento via RTC DS3231 sincronizado por NTP (horários configurados: `06h00`, `13h00`, `19h00` e `19h15`, com acionamento do motor DC de 16 rpm por 5 s) e botão físico manual (`GPIO14`).
- **Monitoramento de Nível:** Sensor ultrassônico `HC-SR04` mapeado de `3,0 cm` (100%) a `18,5 cm` (0%), exibido em display `OLED SSD1306` e sinalizado por LEDs (Verde >= 50%, Amarelo 20%–49%, Vermelho <= 19%).
- **Proteção de Sobrecorrente:** Sensor `INA219` com leitura a cada ~20 ms; corta o relé após 3 leituras consecutivas acima de `1000 mA` (ignorando os `400 ms` iniciais de partida), com rearme pelo botão `GPIO4` pressionado por 3 s.
- **Nuvem e Interface Web:** Comunicação assíncrona via FreeRTOS (fila de 10 eventos no núcleo 0) enviando registros para o **Firebase Realtime Database** (`/atual` e `/leituras`) e exibição em painel web responsivo.

---

## Links do Projeto
- **Apresentação (~30 min):** [Apresentação-Petfeeder.mp4](https://drive.google.com/file/d/1FfSlexI3gWvl0hP26BGKh2bi0C6JUJTe/view?usp=drivesdk)
- **Vídeos Demonstrativos:** [Pasta Videos no GitHub](https://github.com/Projetoufu/PetFeeder/tree/main/Videos)
