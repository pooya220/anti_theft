

#include <Adafruit_GFX.h>
#include <Adafruit_TFTLCD.h>
#include <TouchScreen.h>
#include <string.h>
#include <stdlib.h>

// ===== PARALLEL TFT =====
#define LCD_CS    A3
#define LCD_CD    A2
#define LCD_WR    A1
#define LCD_RD    A0
#define LCD_RESET A4

Adafruit_TFTLCD tft(LCD_CS, LCD_CD, LCD_WR, LCD_RD, LCD_RESET);

// ===== RESISTIVE TOUCH =====
#define YP A3
#define XM A2
#define YM 9
#define XP 8

#define TS_MINX 150
#define TS_MINY 120
#define TS_MAXX 920
#define TS_MAXY 940

TouchScreen touch(XP, YP, XM, YM, 300);

// ===== HUAWEI 3G HARDWARE UART =====
#define MODEM_BAUD 115200
const char PANIC_SMS_TEXT[] = {'P','A','N','I','C','\0'};
const char ACTIVE_SMS_TEXT[] = {'A','C','T','I','V','E','\0'};
const char DEACTIVE_SMS_TEXT[] = {'D','E','A','C','T','I','V','E','\0'};

// ===== ALARM PINS =====
// Final Leonardo wiring:
//   Alarm output (buzzer/relay driver) -> D13
//   Door   -> D12       Motion/PIR -> D11
//   Remote -> D10
//   Panic  -> A5
#define OUTPUT_PIN 13
#define DOOR_PIN   12
#define PIR_PIN    11
#define REMOTE_PIN 10
#define PANIC_PIN  A5

// Sensor inputs use the Leonardo's internal pull-ups. The PIR is wired as a
// normally-closed contact: closed/normal = LOW, while motion or a broken
// sensor wire opens the contact and reads HIGH.
#define PIR_ACTIVE_LEVEL    HIGH
#define DOOR_ACTIVE_LEVEL   LOW
#define REMOTE_ACTIVE_LEVEL HIGH
#define PANIC_ACTIVE_LEVEL  LOW

// Set to 1 only when external 10K pull-down resistors and active-HIGH
// sensors are installed. For the current temporary test, use pull-ups.
#define SENSOR_INPUTS_USE_EXTERNAL_PULLDOWN 0

// RXC6 D0/VT is a push-pull active-HIGH output: it goes HIGH while a valid
// learned remote command is received.  Do not enable the internal pull-up.
#define REMOTE_USES_PULLUP 0

// 0 = safe startup in DISARMED, 1 = start ARMED after reset.
#define STARTUP_ARMED 0

// ===== ALERT SETTINGS =====
#define ALERT_NUMBER_COUNT 3

// Keep personal alert recipients in the ignored local config file.
#if defined(__has_include)
#  if __has_include("../anti_theft_config.h")
#    include "../anti_theft_config.h"
#  endif
#endif

#ifndef ALERT_NUMBER_1
#define ALERT_NUMBER_1 ""
#endif
#ifndef ALERT_NUMBER_2
#define ALERT_NUMBER_2 ""
#endif
#ifndef ALERT_NUMBER_3
#define ALERT_NUMBER_3 ""
#endif

const char ALERT_NUMBERS[ALERT_NUMBER_COUNT][20] = {
  ALERT_NUMBER_1,
  ALERT_NUMBER_2,
  ALERT_NUMBER_3
};

// The message is intentionally ASCII for maximum modem compatibility.
#define ALARM_SMS_TEXT "ALARM"

const unsigned long SMS_PROMPT_TIMEOUT = 6000UL;
const unsigned long SMS_RESULT_TIMEOUT = 15000UL;
const unsigned long CALL_SETUP_TIMEOUT = 7000UL;
const unsigned long CALL_DURATION = 12000UL;
const unsigned long HANGUP_TIMEOUT = 3000UL;

// ===== COLORS =====
#define BLACK    0x0000
#define WHITE    0xFFFF
#define BLUE     0x001F
#define RED      0xF800
#define GREEN    0x07E0
#define YELLOW   0xFFE0
#define DARKGREY 0x7BEF

// ===== ALARM STATE =====
enum AlarmState {
  DISARMED,
  ARMING,
  ARMED,
  ALARM
};

AlarmState alarmState = DISARMED;
bool remoteWasPressed = false;
bool touchHoldActive = false;
bool holdProgressVisible = false;
bool sleepScreenActive = false;
bool panicAlertLatched = false;
bool panicRawState = false;
bool panicStableState = false;
unsigned long lastRemoteEvent = 0;
unsigned long panicLastChange = 0;
unsigned long touchHoldStarted = 0;
unsigned long lastValidTouchAt = 0;
unsigned long lastActivityAt = 0;
unsigned long armingDeadline = 0;
byte armingSecondsRemaining = 0;

// Reed switches can bounce for a few milliseconds when the door moves.
bool doorRawState = false;
bool doorStableState = false;
unsigned long doorLastChange = 0;

const unsigned long INPUT_DEBOUNCE_MS = 350UL;
const unsigned long PANIC_DEBOUNCE_MS = 60UL;
const unsigned long TOUCH_ARM_HOLD_MS = 5000UL;
const unsigned long TOUCH_ALARM_HOLD_MS = 5000UL;
const unsigned long TOUCH_RELEASE_GRACE_MS = 300UL;
const unsigned long ARMING_DELAY_MS = 30000UL;
const unsigned long DOOR_DEBOUNCE_MS = 60UL;
const unsigned long SLEEP_TIMEOUT_MS = 60000UL;
const unsigned long STATE_BEEP_MS = 500UL;

// ===== BUZZER =====
unsigned long stateBeepUntil = 0;
// ===== MODEM STATUS =====
enum ModemSimState {
  MODEM_SIM_UNKNOWN,
  MODEM_SIM_READY,
  MODEM_SIM_ABSENT,
  MODEM_SIM_PIN_REQUIRED
};

ModemSimState modemSimState = MODEM_SIM_UNKNOWN;
byte modemRegistration = 255; // +CREG/+CGREG: 1=home, 5=roaming
bool modemLinkAlive = false;
bool modemStatusDirty = true;
unsigned long lastModemResponseAt = 0;

// Poll status periodically.  Polling is skipped while an SMS/call sequence is
// active, so these checks cannot compete with alert commands.
const unsigned long MODEM_STATUS_INTERVAL = 5000UL;
const unsigned long MODEM_QUERY_GAP = 700UL;
const unsigned long MODEM_RESPONSE_TIMEOUT = 75000UL;
unsigned long nextModemPollAt = 0;
unsigned long nextModemQueryAt = 0;
byte modemPollStep = 0;

char modemLine[80];
byte modemLineLength = 0;
bool modemSmsBodyPending = false;

// ===== MODEM EVENTS USED BY THE NON-BLOCKING ALERT SEQUENCE =====
bool modemOkEvent = false;
bool modemErrorEvent = false;
bool modemPromptEvent = false;
bool modemSmsAcceptedEvent = false;
bool modemCallEndedEvent = false;

enum GsmAlertState {
  GSM_ALERT_IDLE,
  GSM_ALERT_WAIT_CMGF,
  GSM_ALERT_WAIT_SMS_PROMPT,
  GSM_ALERT_WAIT_SMS_RESULT,
  GSM_ALERT_WAIT_DIAL,
  GSM_ALERT_CALLING,
  GSM_ALERT_WAIT_HANGUP
};

enum GsmAlertKind {
  GSM_ALERT_ALARM,
  GSM_ALERT_PANIC,
  GSM_ALERT_ACTIVE,
  GSM_ALERT_DEACTIVE
};

GsmAlertState gsmAlertState = GSM_ALERT_IDLE;
byte gsmAlertNumberIndex = 0;
GsmAlertKind gsmAlertKind = GSM_ALERT_ALARM;
byte pendingAlert = 0;
unsigned long gsmAlertDeadline = 0;

// ===== PROTOTYPES =====
void drawMainScreen();
void drawStatusBar(bool doorOpen, bool motion, bool panic);
void refreshStatusBarIfNeeded(bool forceRedraw = false);
void processRemote();
void processTouch();
void processAlarmInputs();
bool readDoorOpen();
bool readTouchPoint(int &x, int &y);
bool isTouchInCenter(int x, int y);
void completeTouchHold(unsigned long now);
void setAlarmState(AlarmState newState);
void updateArmingCountdown();
void updateBuzzer();
void updateSleepScreen();
void drawSleepScreen();
void drawDinoScene();
void drawHoldProgress(byte percent, uint16_t color);
void drawArmingCountdown(byte seconds);
void drawBoldLine(int x0, int y0, int x1, int y1, uint16_t color);
void drawStateIcon(uint16_t color);
void drawLockIcon(int x, int y, uint16_t color, bool locked);
void drawWarningIcon(int x, int y);
void drawDoorIcon(int x, int y, uint16_t color, bool open);
void drawPersonIcon(int x, int y, uint16_t color);
void drawPanicIcon(int x, int y, uint16_t color, bool active);
void drawNetworkIcon(int x, int y, uint16_t color);
void drawSimIcon(int x, int y, uint16_t color);

void printModemTraffic();
void debugMark(char mark);
void updateModemStatus();
void sendModemQuery(const __FlashStringHelper *command);
void feedModemParser(char c);
void processModemLine();
void processSysInfoLine();
int parseRegistrationState(const char *line);
void setModemSimState(ModemSimState newState);
void setModemRegistration(byte newState);

void clearModemEvents();
void sendAlertCommand(const __FlashStringHelper *command);
bool gsmAlertBusy();
bool gsmAlertSmsOnly();
byte findFirstAlertNumber();
void startGsmAlertSequence(GsmAlertKind kind);
void beginSmsForCurrentNumber();
void beginCallForCurrentNumber();
void finishCurrentAlertNumber();
void continueSmsAlert();
void cancelGsmAlert();
void updateGsmAlert();

// ===== SETUP =====
void setup() {
  Serial.begin(115200);
  Serial1.begin(MODEM_BAUD); // Leonardo D0/D1
  debugMark('B');

  pinMode(OUTPUT_PIN, OUTPUT);
  digitalWrite(OUTPUT_PIN, LOW);

  // The PIR is a normally-closed contact. Its internal pull-up makes a
  // contact opening (motion or a disconnected wire) read HIGH.
  pinMode(PIR_PIN, INPUT_PULLUP);
  pinMode(DOOR_PIN, INPUT_PULLUP);
  pinMode(PANIC_PIN, INPUT_PULLUP);

#if REMOTE_USES_PULLUP
  pinMode(REMOTE_PIN, INPUT_PULLUP);
#else
  pinMode(REMOTE_PIN, INPUT);
#endif

  doorRawState = digitalRead(DOOR_PIN) == DOOR_ACTIVE_LEVEL;
  doorStableState = doorRawState;
  doorLastChange = millis();
 