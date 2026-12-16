#include "Arduino_SensorKit.h"

#define SYNC_PATTERN 0xABCD1234
#define START_BYTE 0x11
#define BUZZER 5
#define Environment Environment_I2C
#define POTENTIOMETER A0
#define BUTTON 4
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
#define LED 6

// Global variables
bool ledState = false;
int sound_sensor = A2;

// Sensor packets are sent on a timer so loop() never has to wait
const unsigned long SEND_INTERVAL_MS = 1000;
unsigned long lastSendTime = 0;

// The button reads HIGH while pressed. A new level has to hold for
// DEBOUNCE_MS before it counts, which filters out contact bounce.
const unsigned long DEBOUNCE_MS = 30;
int buttonState = LOW;       // Debounced level
int lastButtonReading = LOW; // Raw level from the previous pass
unsigned long lastButtonChange = 0;

// Screen mode, flipped by each button press or TOGGLE_SCREEN command
const uint8_t SCREEN_READINGS = 0; // Temperature and humidity text
const uint8_t SCREEN_GRAPH = 1;    // Potentiometer graph
uint8_t screenMode = SCREEN_READINGS;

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

// Graph style: true fills a bar under each sample, false draws a single dot
const bool GRAPH_BARS = true;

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
  int soundValue;
};

struct __attribute__((packed)) Pot_Payload {
  uint8_t id;
  int potValue;
};

struct __attribute__((packed)) OLED_Payload {
  uint8_t id;
  int16_t temp;
  int16_t humidity;

};


void sendSoundTelemetry() {
  int soundValue = 0; //create variable to store many different readings
  for (int i = 0; i < 32; i++) //create a for loop to read 
  { soundValue += analogRead(sound_sensor);  } //read the sound sensor
 
  soundValue >>= 5; //bitshift operation 

  Sound_Payload data = { SOUND_ID, soundValue };

  int SOUND_PAYLOAD_LEN = sizeof(uint32_t) + 1 + sizeof(Sound_Payload);
  uint8_t buffer[SOUND_PAYLOAD_LEN];

  // Sets sync data
  uint32_t sync = SYNC_PATTERN;
  memcpy(buffer, &sync, sizeof(sync));

  // Sets the length of data
  uint8_t length = sizeof(Sound_Payload);
  buffer[sizeof(sync)] = length;

  // Sets the data
  memcpy(buffer + sizeof(sync) + 1, &data, sizeof(Sound_Payload));

  // Send the packet
  Serial.write(buffer, SOUND_PAYLOAD_LEN);
}

void sendPotTelemetry(int potValue) {
  int value = map(potValue, 0, 1023, 0, 100); // Map the potentiometer value to a percentage (0-100)

  Pot_Payload data = { POTENTIOMETER_ID, value };

  int POT_PAYLOAD_LEN = sizeof(uint32_t) + 1 + sizeof(Pot_Payload);
  uint8_t buffer[POT_PAYLOAD_LEN];

  // Sets sync data
  uint32_t sync = SYNC_PATTERN;
  memcpy(buffer, &sync, sizeof(sync));

  // Sets the length of data
  uint8_t length = sizeof(Pot_Payload);
  buffer[sizeof(sync)] = length;

  // Sets the data
  memcpy(buffer + sizeof(sync) + 1, &data, sizeof(Pot_Payload));

  // Send the packet
  Serial.write(buffer, POT_PAYLOAD_LEN);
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

  int DHT_PAYLOAD_LEN = sizeof(uint32_t) + 1 + sizeof(DHT_Payload);
  uint8_t buffer[DHT_PAYLOAD_LEN];

  // Sets sync data
  uint32_t sync = SYNC_PATTERN;
  memcpy(buffer, &sync, sizeof(sync));

  // Sets the length of data
  uint8_t length = sizeof(DHT_Payload);
  buffer[sizeof(sync)] = length;

  // Sets the data
  memcpy(buffer + sizeof(sync) + 1, &data, sizeof(DHT_Payload));

  // Send the packet
  Serial.write(buffer, DHT_PAYLOAD_LEN);
} 

void sendAccTelemetry() {
  // Read sensors
  float x = Accelerometer.readX();
  float y = Accelerometer.readY();
  float z = Accelerometer.readZ();

  Acc_Payload data = { ACCELEROMETER_ID, x, y, z };

  int ACC_PAYLOAD_LEN = sizeof(uint32_t) + 1 + sizeof(Acc_Payload);
  uint8_t buffer[ACC_PAYLOAD_LEN];

  // Sets sync data
  uint32_t sync = SYNC_PATTERN;
  memcpy(buffer, &sync, sizeof(sync));

  // Sets the length of data
  uint8_t length = sizeof(Acc_Payload);
  buffer[sizeof(sync)] = length;

  // Sets the data
  memcpy(buffer + sizeof(sync) + 1, &data, sizeof(Acc_Payload));

  // Send the packet
  Serial.write(buffer, ACC_PAYLOAD_LEN);
}

void sendBMPTelemetry() {
  // Read sensors
  float temp     = Pressure.readTemperature();
  float pressure = Pressure.readPressure();
  float altitude = Pressure.readAltitude();

  BMP_Payload data = { BMP280_ID, temp, pressure, altitude };

  // Holds the actual packet data
  int BMP_PAYLOAD_LEN = sizeof(uint32_t) + 1 + sizeof(BMP_Payload);
  uint8_t buffer[BMP_PAYLOAD_LEN];

  // Sets sync data
  uint32_t sync = SYNC_PATTERN;
  memcpy(buffer, &sync, sizeof(sync));

  // Sets the length of data
  uint8_t length = sizeof(BMP_Payload);
  buffer[sizeof(sync)] = length;

  // Sets the data
  memcpy(buffer + sizeof(sync) + 1, &data, sizeof(BMP_Payload));

  // Send the packet
  Serial.write(buffer, BMP_PAYLOAD_LEN);
}


void drawTextScreen() {
  // Values from the last updateEnvironment()
  int16_t humidity = Environment.getHumidity();
  int16_t temp = Environment.getTemperature();

  // Draw the each line padded to full width so a shrinking value doesn't
  // leave stale digits behind (65 -> 9 would otherwise read "95")
  char temp_line[OLED_COLUMNS + 1];
  snprintf(temp_line, sizeof(temp_line), "Temp: %d C", temp);
  for (uint8_t i = strlen(temp_line); i < OLED_COLUMNS; i++) temp_line[i] = ' ';
  temp_line[OLED_COLUMNS] = '\0';

  char humidity_line[OLED_COLUMNS + 2];
  snprintf(humidity_line, sizeof(humidity_line), "Humidity: %d%%", humidity);
  for (uint8_t i = strlen(humidity_line); i < OLED_COLUMNS; i++) humidity_line[i] = ' ';
  humidity_line[OLED_COLUMNS] = '\0';


  // Bold and double height (two rows per line) so the readings stand out
  Oled.setFont(u8x8_font_victoriabold8_r);
  Oled.draw1x2String(0, 0, temp_line);     // Rows 0 and 1
  Oled.draw1x2String(0, 3, humidity_line); // Rows 3 and 4
  Oled.refreshDisplay();                   // Update the Display
}

// Draws the note at the bottom of the readings screen, in a smaller and thinner
// font than the readings. drawTextScreen() never touches these rows, so this
// only needs to run when that screen first appears.
void drawReadingsNote() {
  Oled.setFont(u8x8_font_5x7_r);
  Oled.setCursor(0, 6);
  Oled.print(F("Press button to"));
  Oled.setCursor(1, 7);
  Oled.print(F("toggle screen"));
}

// Draws the title above the graph. drawGraphRow() never touches this row, so it
// only needs to run when switching to the graph.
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
        bool lit = GRAPH_BARS ? (gy >= OLED_HEIGHT - h) : (gy == OLED_HEIGHT - 1 - h);
        if (lit) column |= 1 << b;
      }
      tile[i] = column;
    }
    Oled.drawTile(c, t, 1, tile);
  }
}

// Draws the next row of the graph, if a redraw is in progress
void updateGraphScreen() {
  if (screenMode == SCREEN_GRAPH && graphRow < OLED_ROWS) {
    drawGraphRow(graphRow);
    graphRow++;
  }
}

void sendOLEDTelemetry() {
  // Same values drawTextScreen() shows, from the last updateEnvironment()
  int16_t humidity = Environment.getHumidity();
  int16_t temp = Environment.getTemperature();

  OLED_Payload data = { OLED_ID, temp, humidity };

  int OLED_PAYLOAD_LEN = sizeof(uint32_t) + 1 + sizeof(OLED_Payload);
  uint8_t buffer[OLED_PAYLOAD_LEN];

  // Sets sync data
  uint32_t sync = SYNC_PATTERN;
  memcpy(buffer, &sync, sizeof(sync));

  // Sets the length of data
  uint8_t length = sizeof(OLED_Payload);
  buffer[sizeof(sync)] = length;

  // Sets the data
  memcpy(buffer + sizeof(sync) + 1, &data, sizeof(OLED_Payload));

  // Send the packet
  Serial.write(buffer, OLED_PAYLOAD_LEN);
}

// Switches between the two screens, for both the button and the COSMOS command
void toggleScreen() {
  screenMode = (screenMode == SCREEN_READINGS) ? SCREEN_GRAPH : SCREEN_READINGS;
  Oled.clearDisplay(); // Remove what the previous mode drew
  if (screenMode == SCREEN_READINGS) {
    drawTextScreen();
    drawReadingsNote();
  } else {
    drawGraphTitle();
    graphRow = GRAPH_TOP_ROW; // Start drawing the graph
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
  int reading = digitalRead(BUTTON);

  // Restart the debounce timer whenever the raw level changes
  if (reading != lastButtonReading) {
    lastButtonReading = reading;
    lastButtonChange = millis();
  }

  // Accept the new level once it has been stable for long enough
  if (reading != buttonState && millis() - lastButtonChange >= DEBOUNCE_MS) {
    buttonState = reading;
    // Act on the press only, not on the release
    if (buttonState == HIGH) {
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
  if (screenMode == SCREEN_READINGS) {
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
