#include <SPI.h>
#include <MFRC522.h>
#include <Keypad.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Servo.h>
#include <EEPROM.h>
#include <string.h>
#include <stdio.h>

#define SS_PIN 10
#define RST_PIN 9
#define SERVO_PIN A0
#define BUZZER_PIN A1
#define REED_PIN A2
#define LED_PIN A3

MFRC522 rfid(SS_PIN, RST_PIN);
LiquidCrystal_I2C lcd(0x27, 16, 2);
Servo lockServo;

const int LOCK_ANGLE = 30;
const int OPEN_ANGLE = 120;

const unsigned long OPEN_TIME = 15000UL;
const unsigned long LOCKOUT_TIME = 30000UL;
const unsigned long PIN_TIMEOUT = 30000UL;
const unsigned long DOOR_CLOSE_DELAY = 2000UL;
const unsigned long ADMIN_TIMEOUT = 60000UL;

const byte MAX_ATTEMPTS = 3;
const byte MAX_USERS = 10;

const char ADMIN_PASSWORD[] = "0000";

const uint32_t DB_MAGIC = 0x52464933UL;
const int COUNT_ADDRESS = 4;
const int DATA_ADDRESS = 5;

struct UserRecord {
  byte uidLength;
  byte uid[10];
  char name[12];
  char pin[5];
};

UserRecord users[MAX_USERS];
UserRecord pendingUser;

byte cardCount = 0;

const byte ROWS = 4;
const byte COLS = 3;

char keys[ROWS][COLS] = {
  {'1', '2', '3'},
  {'4', '5', '6'},
  {'7', '8', '9'},
  {'*', '0', '#'}
};

byte rowPins[ROWS] = {8, 7, 6, 5};
byte colPins[COLS] = {4, 3, 2};

Keypad keypad = Keypad(
  makeKeymap(keys),
  rowPins,
  colPins,
  ROWS,
  COLS
);

enum SystemState {
  STATE_LOCKED,
  STATE_PASSWORD,
  STATE_OPEN,
  STATE_ALARM,
  STATE_LOCKOUT
};

enum AdminState {
  ADMIN_IDLE,
  ADMIN_LOGIN,
  ADMIN_MENU,
  ADMIN_ADD_CARD,
  ADMIN_ADD_PIN,
  ADMIN_LIST,
  ADMIN_DELETE,
  ADMIN_CONFIRM_DELETE
};

SystemState state = STATE_LOCKED;
AdminState adminState = ADMIN_IDLE;

int currentUser = -1;
byte failedAttempts = 0;
byte adminFailures = 0;

int lastCountdown = -1;

byte selectedUser = 0;

char inputBuffer[7] = "";
byte inputLength = 0;

unsigned long stateStart = 0;
unsigned long lockoutStart = 0;
unsigned long adminStart = 0;
unsigned long messageStart = 0;
unsigned long doorClosedSince = 0;

bool lockoutActive = false;
bool temporaryMessage = false;
bool previousDoorOpen = false;
bool closingConfirmation = false;
bool doorWarning = false;

void showMessage(
  const __FlashStringHelper* line1,
  const __FlashStringHelper* line2
) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(line1);
  lcd.setCursor(0, 1);
  lcd.print(line2);
}

void showHome() {
  showMessage(
    F("SECURITY SYSTEM"),
    F("Scan card/*Admin")
  );

  Serial.println(F("Scan your card..."));
}

void clearInput() {
  inputLength = 0;
  inputBuffer[0] = '\0';
}

void showMaskedInput(
  const __FlashStringHelper* title
) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(title);
  lcd.setCursor(0, 1);

  for (byte i = 0; i < inputLength; i++) {
    lcd.print('*');
  }
}

bool addDigit(char key, byte maximum) {
  if (key >= '0' && key <= '9') {
    if (inputLength < maximum) {
      inputBuffer[inputLength++] = key;
      inputBuffer[inputLength] = '\0';
      return true;
    }
  }

  return false;
}

bool validPIN(const char* pin) {
  if (strlen(pin) != 4) {
    return false;
  }

  for (byte i = 0; i < 4; i++) {
    if (pin[i] < '0' || pin[i] > '9') {
      return false;
    }
  }

  return true;
}

void saveDatabase() {
  for (byte i = 0; i < cardCount; i++) {
    EEPROM.put(
      DATA_ADDRESS + i * sizeof(UserRecord),
      users[i]
    );
  }

  EEPROM.update(COUNT_ADDRESS, cardCount);
  EEPROM.put(0, DB_MAGIC);

  Serial.println(F("Database Saved to EEPROM"));
}

void createDefaultUsers() {
  memset(users, 0, sizeof(users));

  cardCount = 2;

  users[0].uidLength = 4;
  users[0].uid[0] = 0xDE;
  users[0].uid[1] = 0xAD;
  users[0].uid[2] = 0x00;
  users[0].uid[3] = 0x01;

  strcpy(users[0].name, "DemoUser1");
  strcpy(users[0].pin, "1111");

  users[1].uidLength = 4;
  users[1].uid[0] = 0xDE;
  users[1].uid[1] = 0xAD;
  users[1].uid[2] = 0x00;
  users[1].uid[3] = 0x02;

  strcpy(users[1].name, "DemoUser2");
  strcpy(users[1].pin, "2222");

  saveDatabase();
}

void loadDatabase() {
  uint32_t magic = 0;

  EEPROM.get(0, magic);

  if (magic != DB_MAGIC) {
    createDefaultUsers();
    return;
  }

  cardCount = EEPROM.read(COUNT_ADDRESS);

  if (cardCount == 0 || cardCount > MAX_USERS) {
    createDefaultUsers();
    return;
  }

  for (byte i = 0; i < cardCount; i++) {
    EEPROM.get(
      DATA_ADDRESS + i * sizeof(UserRecord),
      users[i]
    );

    users[i].name[11] = '\0';
    users[i].pin[4] = '\0';

    byte len = users[i].uidLength;

    if ((len != 4 && len != 7 && len != 10) ||
        !validPIN(users[i].pin)) {
      createDefaultUsers();
      return;
    }
  }

  Serial.println(F("EEPROM Database Loaded"));
}

void printUID(const byte* uid, byte length) {
  for (byte i = 0; i < length; i++) {
    if (uid[i] < 0x10) {
      Serial.print('0');
    }

    Serial.print(uid[i], HEX);

    if (i < length - 1) {
      Serial.print(' ');
    }
  }
}

int findCard(const byte* uid, byte length) {
  for (byte i = 0; i < cardCount; i++) {
    if (users[i].uidLength == length &&
        memcmp(users[i].uid, uid, length) == 0) {
      return i;
    }
  }

  return -1;
}

void listUsersSerial() {
  Serial.println(F("----------------"));
  Serial.println(F("REGISTERED USERS"));

  for (byte i = 0; i < cardCount; i++) {
    Serial.print(i + 1);
    Serial.print(F(". "));
    Serial.print(users[i].name);
    Serial.print(F(" | UID: "));

    printUID(
      users[i].uid,
      users[i].uidLength
    );

    Serial.println();
  }

  Serial.print(F("Total Users: "));
  Serial.println(cardCount);
  Serial.println(F("----------------"));
}

void assignUserName() {
  for (byte n = 1; n <= MAX_USERS; n++) {
    char candidate[12];

    snprintf(
      candidate,
      sizeof(candidate),
      "User %u",
      (unsigned int)n
    );

    bool exists = false;

    for (byte i = 0; i < cardCount; i++) {
      if (strcmp(users[i].name, candidate) == 0) {
        exists = true;
        break;
      }
    }

    if (!exists) {
      strcpy(pendingUser.name, candidate);
      return;
    }
  }

  strcpy(pendingUser.name, "New User");
}

bool isDoorOpen() {
  return digitalRead(REED_PIN) == HIGH;
}

void resetClosingConfirmation() {
  closingConfirmation = false;
  doorClosedSince = 0;
}

bool confirmDoorClosed(
  bool doorOpen,
  unsigned long now
) {
  if (doorOpen) {
    resetClosingConfirmation();
    return false;
  }

  if (!closingConfirmation) {
    closingConfirmation = true;
    doorClosedSince = now;

    Serial.println(F("Door Closing Detected"));
    Serial.println(F("Confirming Closure: 2 seconds"));

    showMessage(
      F("CLOSING DOOR"),
      F("Please wait...")
    );

    return false;
  }

  if (now - doorClosedSince >= DOOR_CLOSE_DELAY) {
    resetClosingConfirmation();

    Serial.println(F("Door Closure Confirmed"));

    return true;
  }

  return false;
}

void cancelAdmin() {
  adminState = ADMIN_IDLE;

  clearInput();

  memset(
    &pendingUser,
    0,
    sizeof(pendingUser)
  );
}

void lockDoor() {
  lockServo.write(LOCK_ANGLE);

  digitalWrite(LED_PIN, LOW);
  digitalWrite(BUZZER_PIN, LOW);

  state = STATE_LOCKED;
  stateStart = millis();

  currentUser = -1;

  temporaryMessage = false;
  doorWarning = false;

  cancelAdmin();
  resetClosingConfirmation();

  Serial.println(F("----------------"));
  Serial.println(F("Door Locked"));

  showHome();
}

void unlockDoor() {
  cancelAdmin();

  lockServo.write(OPEN_ANGLE);

  digitalWrite(LED_PIN, HIGH);
  digitalWrite(BUZZER_PIN, LOW);

  state = STATE_OPEN;
  stateStart = millis();

  failedAttempts = 0;
  adminFailures = 0;
  lockoutActive = false;
  doorWarning = false;

  resetClosingConfirmation();

  Serial.println(F("Access Granted"));

  Serial.print(F("Authorized User: "));
  Serial.println(users[currentUser].name);

  Serial.println(F("Door Unlocked"));
  Serial.println(F("Auto Relock: 15 seconds"));

  showMessage(
    F("ACCESS GRANTED"),
    F("Door Unlocked")
  );
}

void startLockout() {
  cancelAdmin();

  state = STATE_LOCKOUT;
  lockoutStart = millis();

  lockoutActive = true;
  lastCountdown = -1;

  currentUser = -1;

  resetClosingConfirmation();

  digitalWrite(LED_PIN, LOW);
  digitalWrite(BUZZER_PIN, HIGH);

  Serial.println(F("SECURITY LOCKOUT"));
  Serial.println(F("Too many failed attempts"));
  Serial.println(F("Wait 30 seconds"));

  showMessage(
    F("SYSTEM LOCKED"),
    F("Wait 30 seconds")
  );
}

void startAlarm() {
  cancelAdmin();

  state = STATE_ALARM;
  stateStart = millis();

  currentUser = -1;
  temporaryMessage = false;

  resetClosingConfirmation();

  lockServo.write(OPEN_ANGLE);

  digitalWrite(LED_PIN, LOW);
  digitalWrite(BUZZER_PIN, HIGH);

  Serial.println(F("!!! SECURITY ALERT !!!"));
  Serial.println(F("Unauthorized Door Opening"));

  showMessage(
    F("!!! ALARM !!!"),
    F("Close the door")
  );
}

void showAdminMenu() {
  adminState = ADMIN_MENU;
  adminStart = millis();

  clearInput();

  showMessage(
    F("1:Add  2:Delete"),
    F("3:List  0:Exit")
  );

  Serial.println(F("ADMIN MENU"));
  Serial.println(F("1 - Add User"));
  Serial.println(F("2 - Delete User"));
  Serial.println(F("3 - List Users"));
  Serial.println(F("0 - Exit"));
}

void startAdminLogin() {
  adminState = ADMIN_LOGIN;
  adminStart = millis();

  clearInput();

  Serial.println(F("Admin Login Requested"));

  showMaskedInput(
    F("ADMIN PASSWORD")
  );
}

void exitAdmin() {
  cancelAdmin();

  Serial.println(F("Admin Logged Out"));

  showHome();
}

void showSelectedUser() {
  lcd.clear();
  lcd.setCursor(0, 0);

  lcd.print(selectedUser + 1);
  lcd.print('/');
  lcd.print(cardCount);
  lcd.print(' ');
  lcd.print(users[selectedUser].name);

  lcd.setCursor(0, 1);

  if (adminState == ADMIN_DELETE) {
    lcd.print(F("4/6 #Del *Back"));
  } else {
    lcd.print(F("4:< 6:> *Back"));
  }
}

void showDeleteConfirmation() {
  lcd.clear();

  lcd.setCursor(0, 0);
  lcd.print(F("Delete "));
  lcd.print(selectedUser + 1);
  lcd.print('?');

  lcd.setCursor(0, 1);
  lcd.print(F("#Yes *No"));
}

void deleteSelectedUser() {
  if (cardCount <= 1) {
    Serial.println(F("Cannot Delete Last User"));

    showAdminMenu();
    return;
  }

  Serial.print(F("Deleted User: "));
  Serial.println(users[selectedUser].name);

  for (byte i = selectedUser;
       i + 1 < cardCount;
       i++) {
    users[i] = users[i + 1];
  }

  cardCount--;

  memset(
    &users[cardCount],
    0,
    sizeof(UserRecord)
  );

  saveDatabase();

  Serial.println(F("User Deleted Successfully"));

  listUsersSerial();

  showAdminMenu();
}

void handleAdminCard() {
  if (!rfid.PICC_IsNewCardPresent()) {
    return;
  }

  if (!rfid.PICC_ReadCardSerial()) {
    return;
  }

  byte length = rfid.uid.size;

  if (length != 4 &&
      length != 7 &&
      length != 10) {

    Serial.println(F("Unsupported UID Length"));

  } else if (
    findCard(rfid.uid.uidByte, length) >= 0
  ) {

    Serial.println(F("Card Already Registered"));

    showMessage(
      F("CARD EXISTS"),
      F("Scan another")
    );

  } else {
    memset(
      &pendingUser,
      0,
      sizeof(pendingUser)
    );

    pendingUser.uidLength = length;

    memcpy(
      pendingUser.uid,
      rfid.uid.uidByte,
      length
    );

    assignUserName();

    Serial.print(F("New Card UID: "));

    printUID(
      pendingUser.uid,
      pendingUser.uidLength
    );

    Serial.println();

    Serial.print(F("New User: "));
    Serial.println(pendingUser.name);

    Serial.println(F("Enter New PIN on Keypad"));

    adminState = ADMIN_ADD_PIN;
    adminStart = millis();

    clearInput();

    showMaskedInput(
      F("NEW 4-DIGIT PIN")
    );
  }

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}

void handleAdmin(char key) {
  if (key) {
    adminStart = millis();
  }

  if (adminState == ADMIN_LOGIN) {

    if (key == '*') {
      if (inputLength == 0) {
        exitAdmin();
      } else {
        clearInput();
        showMaskedInput(F("ADMIN PASSWORD"));
      }

    } else if (key == '#') {

      if (strcmp(
        inputBuffer,
        ADMIN_PASSWORD
      ) == 0) {

        adminFailures = 0;

        Serial.println(F("Admin Login Successful"));

        showAdminMenu();

      } else {
        adminFailures++;

        Serial.println(F("Incorrect Admin Password"));

        Serial.print(F("Admin Failed Attempts: "));
        Serial.println(adminFailures);

        clearInput();

        if (adminFailures >= MAX_ATTEMPTS) {
          startLockout();

        } else {
          showMessage(
            F("WRONG PASSWORD"),
            F("Try again")
          );
        }
      }

    } else if (addDigit(key, 6)) {

      showMaskedInput(
        F("ADMIN PASSWORD")
      );
    }

    return;
  }

  if (adminState == ADMIN_MENU) {

    if (key == '1') {

      if (cardCount >= MAX_USERS) {
        Serial.println(F("Database Full"));

        showMessage(
          F("DATABASE FULL"),
          F("* Back")
        );

      } else {
        adminState = ADMIN_ADD_CARD;

        Serial.println(F("Scan New RFID Card"));

        showMessage(
          F("ADD NEW USER"),
          F("Scan new card")
        );
      }

    } else if (key == '2') {

      if (cardCount <= 1) {
        Serial.println(F("Cannot Delete Last User"));

        showMessage(
          F("LAST USER"),
          F("* Back")
        );

      } else {
        selectedUser = 0;
        adminState = ADMIN_DELETE;

        showSelectedUser();
      }

    } else if (key == '3') {

      selectedUser = 0;
      adminState = ADMIN_LIST;

      listUsersSerial();

      showSelectedUser();

    } else if (key == '0') {

      exitAdmin();

    } else if (key == '*') {

      showAdminMenu();
    }

    return;
  }

  if (adminState == ADMIN_ADD_CARD) {

    if (key == '*') {
      Serial.println(F("Add User Cancelled"));

      showAdminMenu();
      return;
    }

    handleAdminCard();
    return;
  }

  if (adminState == ADMIN_ADD_PIN) {

    if (key == '*') {

      if (inputLength == 0) {
        showAdminMenu();

      } else {
        clearInput();

        showMaskedInput(
          F("NEW 4-DIGIT PIN")
        );
      }

    } else if (key == '#') {

      if (!validPIN(inputBuffer)) {

        Serial.println(F("Invalid PIN"));

        clearInput();

        showMessage(
          F("INVALID PIN"),
          F("Enter 4 digits")
        );

        return;
      }

      if (cardCount >= MAX_USERS) {
        showAdminMenu();
        return;
      }

      strcpy(
        pendingUser.pin,
        inputBuffer
      );

      users[cardCount] = pendingUser;
      cardCount++;

      saveDatabase();

      Serial.println(F("New User Saved"));

      Serial.print(F("Name: "));
      Serial.println(pendingUser.name);

      Serial.print(F("Registered Users: "));
      Serial.println(cardCount);

      showAdminMenu();

    } else if (addDigit(key, 4)) {

      showMaskedInput(
        F("NEW 4-DIGIT PIN")
      );
    }

    return;
  }

  if (adminState == ADMIN_LIST ||
      adminState == ADMIN_DELETE) {

    if (key == '6') {

      selectedUser++;

      if (selectedUser >= cardCount) {
        selectedUser = 0;
      }

      showSelectedUser();

    } else if (key == '4') {

      if (selectedUser == 0) {
        selectedUser = cardCount - 1;

      } else {
        selectedUser--;
      }

      showSelectedUser();

    } else if (key == '*') {

      showAdminMenu();

    } else if (
      key == '#' &&
      adminState == ADMIN_DELETE
    ) {

      adminState = ADMIN_CONFIRM_DELETE;

      showDeleteConfirmation();
    }

    return;
  }

  if (adminState == ADMIN_CONFIRM_DELETE) {

    if (key == '#') {

      deleteSelectedUser();

    } else if (key == '*') {

      adminState = ADMIN_DELETE;

      showSelectedUser();
    }
  }
}

void handleNormalCard() {
  if (!rfid.PICC_IsNewCardPresent()) {
    return;
  }

  if (!rfid.PICC_ReadCardSerial()) {
    return;
  }

  currentUser = findCard(
    rfid.uid.uidByte,
    rfid.uid.size
  );

  Serial.print(F("Scanned UID: "));

  printUID(
    rfid.uid.uidByte,
    rfid.uid.size
  );

  Serial.println();

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();

  if (currentUser >= 0) {

    state = STATE_PASSWORD;
    stateStart = millis();

    clearInput();

    Serial.println(F("Card Accepted"));

    Serial.print(F("Welcome, "));
    Serial.println(users[currentUser].name);

    Serial.println(F("Enter PIN:"));

    lcd.clear();

    lcd.setCursor(0, 0);
    lcd.print(F("Hi "));
    lcd.print(users[currentUser].name);

    lcd.setCursor(0, 1);
    lcd.print(F("Enter PIN:"));

  } else {

    Serial.println(F("Access Denied"));
    Serial.println(F("Unauthorized Card"));

    showMessage(
      F("ACCESS DENIED"),
      F("Invalid Card")
    );

    temporaryMessage = true;
    messageStart = millis();
  }
}

void handleUserPIN(
  char key,
  unsigned long now
) {
  if (now - stateStart >= PIN_TIMEOUT) {

    Serial.println(F("PIN Entry Timeout"));

    lockDoor();
    return;
  }

  if (!key) {
    return;
  }

  stateStart = millis();

  if (key == '*') {

    clearInput();

    Serial.println(F("PIN Cleared"));

    showMaskedInput(F("Enter PIN:"));

  } else if (key == '#') {

    Serial.println();

    if (strcmp(
      inputBuffer,
      users[currentUser].pin
    ) == 0) {

      Serial.println(F("Correct PIN"));

      unlockDoor();

    } else {

      failedAttempts++;

      Serial.println(F("Incorrect PIN"));
      Serial.println(F("Access Denied"));

      Serial.print(F("Failed Attempts: "));
      Serial.println(failedAttempts);

      clearInput();

      if (failedAttempts >= MAX_ATTEMPTS) {

        startLockout();

      } else {

        showMessage(
          F("WRONG PIN"),
          F("Try again")
        );

        Serial.print(F("Remaining Attempts: "));

        Serial.println(
          MAX_ATTEMPTS - failedAttempts
        );
      }
    }

  } else if (addDigit(key, 4)) {

    Serial.print('*');

    showMaskedInput(F("Enter PIN:"));
  }
}

void handleOpenDoor(
  bool doorOpen,
  unsigned long now
) {
  if (doorOpen) {

    resetClosingConfirmation();

  } else if (!closingConfirmation) {

    closingConfirmation = true;
    doorClosedSince = now;
  }

  if (now - stateStart < OPEN_TIME) {
    return;
  }

  if (!doorOpen) {

    digitalWrite(BUZZER_PIN, LOW);

    if (now - doorClosedSince >= DOOR_CLOSE_DELAY) {

      Serial.println(F("Door Closure Confirmed"));
      Serial.println(F("Automatic Relock"));

      lockDoor();

    } else if (doorWarning) {

      Serial.println(F("Door Closing Detected"));

      showMessage(
        F("CLOSING DOOR"),
        F("Please wait...")
      );

      doorWarning = false;
    }

  } else {

    if (!doorWarning) {

      doorWarning = true;

      Serial.println(F("Door Left Open"));
      Serial.println(F("Waiting for Door Closure"));

      showMessage(
        F("DOOR LEFT OPEN"),
        F("Please close")
      );
    }

    digitalWrite(
      BUZZER_PIN,
      (now % 1000UL < 200UL) ? HIGH : LOW
    );
  }
}

void handleAlarm(
  bool doorOpen,
  unsigned long now
) {
  digitalWrite(
    BUZZER_PIN,
    doorOpen ? HIGH : LOW
  );

  digitalWrite(
    LED_PIN,
    ((now - stateStart) / 250UL) % 2
  );

  if (confirmDoorClosed(doorOpen, now)) {

    digitalWrite(BUZZER_PIN, LOW);
    digitalWrite(LED_PIN, LOW);

    Serial.println(F("Alarm Cleared"));
    Serial.println(F("Door Closed"));

    if (lockoutActive &&
        now - lockoutStart < LOCKOUT_TIME) {

      lockServo.write(LOCK_ANGLE);

      state = STATE_LOCKOUT;
      lastCountdown = -1;

    } else {

      if (lockoutActive) {
        failedAttempts = 0;
        adminFailures = 0;
        lockoutActive = false;
      }

      lockDoor();
    }
  }
}

void handleLockout(unsigned long now) {

  unsigned long elapsed =
    now - lockoutStart;

  if (elapsed >= LOCKOUT_TIME) {

    failedAttempts = 0;
    adminFailures = 0;

    lockoutActive = false;

    digitalWrite(BUZZER_PIN, LOW);

    Serial.println(F("Lockout Finished"));

    lockDoor();

  } else {

    int remaining =
      (LOCKOUT_TIME - elapsed + 999UL)
      / 1000UL;

    if (remaining != lastCountdown) {

      lastCountdown = remaining;

      lcd.clear();

      lcd.setCursor(0, 0);
      lcd.print(F("SYSTEM LOCKED"));

      lcd.setCursor(0, 1);
      lcd.print(F("Wait "));
      lcd.print(remaining);
      lcd.print(F(" sec"));

      Serial.print(F("Lockout Remaining: "));
      Serial.println(remaining);
    }

    digitalWrite(
      BUZZER_PIN,
      (elapsed < 1000UL) ? HIGH : LOW
    );

    digitalWrite(LED_PIN, LOW);
  }
}

void setup() {

  Serial.begin(9600);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  pinMode(REED_PIN, INPUT_PULLUP);

  SPI.begin();
  rfid.PCD_Init();

  lcd.init();
  lcd.backlight();

  loadDatabase();

  previousDoorOpen = isDoorOpen();

  if (previousDoorOpen) {

    lockServo.write(OPEN_ANGLE);

  } else {

    lockServo.write(LOCK_ANGLE);
  }

  lockServo.attach(SERVO_PIN);

  Serial.println(F("========================"));
  Serial.println(F("Smart RFID Security"));
  Serial.println(F("and Monitoring System"));
  Serial.println(F("V5 - Keypad Admin"));
  Serial.println(F("EEPROM Database"));
  Serial.println(F("========================"));

  Serial.print(F("Registered Users: "));
  Serial.println(cardCount);

  Serial.println(F("Press * for Admin Mode"));

  if (previousDoorOpen) {

    startAlarm();

  } else {

    lockDoor();
  }
}

void loop() {

  unsigned long now = millis();

  bool doorOpen = isDoorOpen();

  char key = keypad.getKey();

  if (doorOpen != previousDoorOpen) {

    if (doorOpen) {

      Serial.println(F("Door Sensor: OPEN"));

      resetClosingConfirmation();

      if (state == STATE_OPEN) {
        doorWarning = false;
      }

      if (state == STATE_ALARM) {

        showMessage(
          F("!!! ALARM !!!"),
          F("Close the door")
        );
      }

    } else {

      Serial.println(F("Door Sensor: CLOSED"));
    }

    previousDoorOpen = doorOpen;
  }

  if (doorOpen &&
      (state == STATE_LOCKED ||
       state == STATE_PASSWORD ||
       state == STATE_LOCKOUT)) {

    startAlarm();

    now = millis();
  }

  if (adminState != ADMIN_IDLE &&
      now - adminStart >= ADMIN_TIMEOUT) {

    cancelAdmin();

    Serial.println(F("Admin Session Expired"));

    if (state == STATE_LOCKED) {
      showHome();
    }
  }

  if (state == STATE_LOCKED) {

    if (adminState != ADMIN_IDLE) {

      handleAdmin(key);
      return;
    }

    if (key == '*') {

      temporaryMessage = false;

      startAdminLogin();
      return;
    }

    if (temporaryMessage) {

      if (now - messageStart >= 2000UL) {

        temporaryMessage = false;

        showHome();
      }

      return;
    }

    handleNormalCard();
  }

  else if (state == STATE_PASSWORD) {

    handleUserPIN(key, now);
  }

  else if (state == STATE_OPEN) {

    handleOpenDoor(doorOpen, now);
  }

  else if (state == STATE_ALARM) {

    handleAlarm(doorOpen, now);
  }

  else if (state == STATE_LOCKOUT) {

    handleLockout(now);
  }
}