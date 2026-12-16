#include "Arduino_SensorKit.h"

#define SYNC_PATTERN 0xABCD1234
#define START_BYTE 0x11
#define Environment Environment_I2C

// Pins
#define BUTTON 4
#define BUZZER 5
#define LED 6
#define POTENTIOMETER A0
int sound_sensor = A2;

// Packet IDs, matching the ID items in tlm.txt
const uint8_t BMP280_ID = 1;
const uint8_t ACCELEROMETER_ID = 2;
const uint8_t DHT20_ID = 3;
const uint8_t SOUND_ID = 4;
const uint8_t OLED_ID = 5;
const uint8_t POTENTIOMETER_ID = 6;

// The OLED is 16 characters wide with the chroma48medium8 font
const uint8_t OLED_COLUMNS = 16;
const uint8_t OLED_ROWS = 8;    // Tile rows, 8 pixels each
const uint8_t OLED_HEIGHT = 64; // Pixels

// Sensor packets are sent on a timer so loop() never has to wait
const unsigned long SEND_INTERVAL_MS = 1000;
unsigned long lastSendTime = 0;

// After the button changes, further changes are ignored for DEBOUNCE_MS because
// the contacts bounce
const unsigned long DEBOUNCE_MS = 30;
bool buttonPressed = false;
unsigned long lastButtonChange = 0;

// false shows the temperature and humidity, true shows the potentiometer graph
bool showGraph = false;

// The potentiometer is sampled on its own timer, whichever screen is showing
const unsigned long SAMPLE_INTERVAL_MS = 125;
unsigned long lastSampleTime = 0;

// Circular buffer of potentiometer samples, one per OLED column, stored as
// pixel heights (0 to GRAPH_HEIGHT - 1). historyNext is the slot the next
// sample goes into, which is also the oldest sample, so column x of the graph
// is history[(historyNext + x) % HISTORY_SIZE].
const uint8_t HISTORY_SIZE = 128;
const uint8_t GRAPH_TOP_ROW = 1; // Tile row 0 holds the title
const uint8_t GRAPH_HEIGHT = OLED_HEIGHT - 8 * GRAPH_TOP_ROW;
uint8_t history[HISTORY_SIZE];
uint8_t historyNext = 0;

// Next tile row of the graph to draw, or OLED_ROWS when it is up to date. Only
// one row is drawn per pass through loop(), so the button is checked in between.
uint8_t graphRow = OLED_ROWS;

void setup() {
  Serial.begin(9600);
  Pressure.begin();
  Accelerometer.begin();
  Environment.begin();
  Environment.requestData(); // Start the first measurement
  pinMode(LED, OUTPUT);
  pinMode(BUZZER, OUTPUT);
  pinMode(POTENTIOMETER, INPUT);
  pinMode(BUTTON, INPUT);
  digitalWrite(LED, LOW);
  Oled.begin();
  Oled.setFlipMode(true); // Sets the rotation of the screen
  drawReadingsNote();
  lastSendTime = millis();
  lastSampleTime = lastSendTime;
}

struct __attribute__((packed)) BMP_Payload {
  uint8_t id;
  float temp;
  float pressure;
  float altitude;
};

struct __attribute__((packed)) Acc_Payload {
  uint8_t id;
  float x;
  float y;
  float z;
};

struct __attribute__((packed)) DHT_Payload {
  uint8_t id;
  float temp;
  float humidity;
};

struct __attribute__((packed)) Sound_Payload {
  uint8_t id;
  int16_t soundValue;
};

struct __attribute__((packed)) Pot_Payload {
  uint8_t id;
  int16_t potValue;
};

struct __attribute__((packed)) OLED_Payload {
  uint8_t id;
  int16_t temp;
  int16_t humidity;

};


// Sends one packet to COSMOS: the sync pattern, the payload length, then the
// payload. The LengthProtocol in plugin.txt uses these to find each packet.
void sendPacket(const void* payload, uint8_t length) {
  uint32_t sync = SYNC_PATTERN;
  Serial.write((const uint8_t*)&sync, sizeof(sync));
  Serial.write(length);
  Serial.write((const uint8_t*)payload, length);
}

void sendSoundTelemetry() {
  int16_t soundValue = 0; //create variable to store many different readings
  for (int i = 0; i < 32; i++) //create a for loop to read 
  { soundValue += analogRead(sound_sensor);  } //read the sound sensor
 
  soundValue >>= 5; //bitshift operation 

  Sound_Payload data = { SOUND_ID, soundValue };
  sendPacket(&data, sizeof(data));
}

void sendPotTelemetry(int potValue) {
  int16_t value = map(potValue, 0, 1023, 0, 100); // Percentage

  Pot_Payload data = { POTENTIOMETER_ID, value };
  sendPacket(&data, sizeof(data));
}

// Takes one reading and uses it for both the graph history and the packet, so
// COSMOS receives the same samples the graph shows
void samplePotentiometer() {
  int potValue = analogRead(POTENTIOMETER);

  // Overwrite the oldest sample, then move on to the next oldest
  history[historyNext] = map(potValue, 0, 1024, 0, GRAPH_HEIGHT);
  historyNext = (historyNext + 1) % HISTORY_SIZE;

  sendPotTelemetry(potValue);
}

// Collects the DHT20 measurement started on the previous call, then starts the
// next one. readTemperature() and readHumidity() would block for the length of
// a measurement, so use getTemperature() and getHumidity() after this instead.
void updateEnvironment() {
  if (!Environment.isMeasuring() && Environment.readData() > 0) {
    Environment.convert();
  }
  Environment.requestData();
}

void sendDHTTelemetry() {
  // Values from the last updateEnvironment()
  float temp = Environment.getTemperature();
  float humidity = Environment.getHumidity();

  DHT_Payload data = { DHT20_ID, temp, humidity };
  sendPacket(&data, sizeof(data));
}

void sendAccTelemetry() {
  float x = Accelerometer.readX();
  float y = Accelerometer.readY();
  float z = Accelerometer.readZ();

  Acc_Payload data = { ACCELEROMETER_ID, x, y, z };
  sendPacket(&data, sizeof(data));
}

void sendBMPTelemetry() {
  float temp     = Pressure.readTemperature();
  float pressure = Pressure.readPressure();
  float altitude = Pressure.readAltitude();

  BMP_Payload data = { BMP280_ID, temp, pressure, altitude };
  sendPacket(&data, sizeof(data));
}

void drawTextScreen() {
  int16_t humidity = Environment.getHumidity();
  int16_t temp = Environment.getTemperature();

  // The trailing spaces erase leftover digits when a value gets shorter
  char temp_line[OLED_COLUMNS + 1];
  snprintf(temp_line, sizeof(temp_line), "Temp: %d C  ", temp);

  char humidity_line[OLED_COLUMNS + 1];
  snprintf(humidity_line, sizeof(humidity_line), "Humidity: %d%%  ", humidity);

  // Bold and double height (two rows per line) so the readings stand out
  Oled.setFont(u8x8_font_victoriabold8_r);
  Oled.draw1x2String(0, 0, temp_line);     // Rows 0 and 1
  Oled.draw1x2String(0, 3, humidity_line); // Rows 3 and 4
}

// drawTextScreen() never touches these rows, so this only needs to run when the
// readings screen first appears
void drawReadingsNote() {
  Oled.setFont(u8x8_font_5x7_r);
  Oled.setCursor(0, 6);
  Oled.print(F("Press button to"));
  Oled.setCursor(1, 7);
  Oled.print(F("toggle screen"));
}

// drawGraphRow() never touches this row, so this only needs to run when the
// graph first appears
void drawGraphTitle() {
  Oled.setFont(u8x8_font_chroma48medium8_r);
  Oled.setCursor(2, 0); // Centered
  Oled.print(F("Pot Position"));
}

// Draws one tile row of the history with the oldest sample on the left. Every
// tile is rewritten, blank pixels included, so there is no need to clear
// between redraws.
void drawGraphRow(uint8_t t) {
  uint8_t tile[8]; // One byte per pixel column, bit 0 at the top

  for (uint8_t c = 0; c < OLED_COLUMNS; c++) {
    for (uint8_t i = 0; i < 8; i++) {
      uint8_t h = history[(historyNext + 8 * c + i) % HISTORY_SIZE];
      uint8_t column = 0;
      for (uint8_t b = 0; b < 8; b++) {
        uint8_t gy = 8 * t + b; // Pixel row, counted from the top
        if (gy >= OLED_HEIGHT - h) column |= 1 << b; // Fill the bar below the sample
      }
      tile[i] = column;
    }
    Oled.drawTile(c, t, 1, tile);
  }
}

// Draws the next row of the graph, if a redraw is in progress
void updateGraphScreen() {
  if (showGraph && graphRow < OLED_ROWS) {
    drawGraphRow(graphRow);
    graphRow++;
  }
}

void sendOLEDTelemetry() {
  // Same values drawTextScreen() shows
  int16_t humidity = Environment.getHumidity();
  int16_t temp = Environment.getTemperature();

  OLED_Payload data = { OLED_ID, temp, humidity };
  sendPacket(&data, sizeof(data));
}

// Switches between the two screens, for both the button and the COSMOS command
void toggleScreen() {
  showGraph = !showGraph;
  Oled.clearDisplay();
  if (showGraph) {
    drawGraphTitle();
    graphRow = GRAPH_TOP_ROW; // Start drawing the graph
  } else {
    drawTextScreen();
    drawReadingsNote();
  }
}

void receiveCommands() {
  while (Serial.available() >= 3) {
    if (Serial.read() == START_BYTE) {
      byte cmdId = Serial.read();
      byte arg = Serial.read();

      switch(cmdId) {
        case 0x01:
          if (arg == 0x00) {
            digitalWrite(LED, LOW);
          } else {
            digitalWrite(LED, HIGH);
          }
          break;
        case 0x02:
          if (arg == 0x00) {
            noTone(BUZZER);
          } else {
            tone(BUZZER, 85);
          }
          break;
        case 0x03:
          toggleScreen(); // arg is not used
          break;
        default:
          continue;
      }
    }
  }
}

void checkButton() {
  bool pressed = digitalRead(BUTTON) == HIGH;

  if (pressed != buttonPressed && millis() - lastButtonChange >= DEBOUNCE_MS) {
    buttonPressed = pressed;
    lastButtonChange = millis();
    // Toggle on the press only, not on the release
    if (pressed) {
      toggleScreen();
    }
  }
}

void sendTelemetry() {
  updateEnvironment();
  sendBMPTelemetry();
  sendAccTelemetry();
  sendDHTTelemetry();
  sendSoundTelemetry();
  if (!showGraph) {
    drawTextScreen();
  }
  sendOLEDTelemetry();
}

void loop() {
  receiveCommands();
  checkButton();

  unsigned long now = millis();
  if (now - lastSampleTime >= SAMPLE_INTERVAL_MS) {
    lastSampleTime = now;
    samplePotentiometer();
    graphRow = GRAPH_TOP_ROW; // Redraw with the new sample
  }
  if (now - lastSendTime >= SEND_INTERVAL_MS) {
    lastSendTime = now;
    sendTelemetry();
  }
  updateGraphScreen();
}
