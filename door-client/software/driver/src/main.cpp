/*-----( Include needed libraries )-----*/
#include <avr/wdt.h>
#include <Arduino.h>
#include <SoftwareSerial.h>

/*-----( Include project files )-----*/
#include "packetqueue.h"
#include "ring.h"
#include "reader.h"
#include "rs485.h"
#include "lcd.h"
#include "audio.h"
#include "strike.h"
#include "config.h"
#include "superserial.h"
#include "utils.h"
#include "messages.h"

namespace {

// Machine states. Each state's work in Loop() also runs the work of the states listed before it.
enum class State : uint8_t  {
  Initializing,
  NoServer,
  Unaddressed,
  WaitSend,
  Ready,
  Unknown     // only used to make the first state change visible in the log
};

constexpr uint8_t SENT_UID_LENGTH = 7;      // bytes of a card UID sent to the server
constexpr uint8_t MAX_READ_FAILURES = 2;    // consecutive reader failures before a watchdog reset
constexpr uint32_t DEBUG_BAUD = 57600;
constexpr uint32_t USB_SERIAL_BAUD = 9600;

// Configuration identifiers in the first byte of an F_SET_CONFIG payload.
constexpr uint8_t CONFIG_ADDRESS = 0x00;
constexpr uint8_t CONFIG_START_TUNE = 0x01;
constexpr uint8_t CONFIG_DEFAULT_LIGHTS = 0x0A;
constexpr uint8_t CONFIG_WAIT_LIGHTS = 0x0B;
constexpr uint8_t CONFIG_ERROR_LIGHTS = 0x0C;
constexpr uint8_t CONFIG_UNLOCK_LIGHTS = 0x0D;
constexpr uint8_t CONFIG_DENY_LIGHTS = 0x0E;

// Results of Reader::poll().
constexpr uint8_t POLL_CARD_READ = 1;
constexpr uint8_t POLL_FAILED = 2;

void watchdogSetup()  {
  cli();       // disable all interrupts
  wdt_reset(); // reset the WDT timer
  /*
   WDTCSR configuration:
   WDIE = 0 :Interrupt Enable
   WDE  = 1 :Reset Enable
   WDP3 = 1 :For 8000ms Time-out
   WDP2 = 0 :For 8000ms Time-out
   WDP1 = 0 :For 8000ms Time-out
   WDP0 = 1 :For 8000ms Time-out
  */
  // Enter Watchdog Configuration mode:
  WDTCSR |= (1<<WDCE) | (1<<WDE);
  // Set Watchdog settings:
  WDTCSR = (0<<WDIE) | (1<<WDE) | (1<<WDP3) | (0<<WDP2) | (0<<WDP1) | (1<<WDP0);
  sei();
}

class DoorClient  {
  public:
    DoorClient();
    void Setup();
    void Loop();

  private:
    void RunReady(uint32_t currentMillis);
    bool RunWaitSend(uint32_t currentMillis);
    void RunUnaddressed();
    void RunNoServer();
    void RunAlways();
    void CheckReader();
    void SendScannedID(const uint8_t* uid);
    void CheckInputs();
    void ProcessMessage();
    void SetConfig(const Message& msg);
    void SetAddress(const Message& msg);
    void SetLightPattern(const Message& msg);
    void UnlockDoor(const Message& msg);
    void QueueInputChange(byte function, bool value);

    SoftwareSerial dbgPort;
    SoftwareSerial* debugPort;    // used by the LOG_* macros
    Reader card_reader;
    rs485 bus;
    Ring statusRing;
    Audio speaker;
    Strike doorLatch;
    Config conf;
    SuperSerial superSerial;
    LCD readout;

    bool alarmButton;
    bool doorState;
    bool doorBell;
    uint32_t lastIDSend;
    uint32_t lastHeartBeat;
    uint32_t lastRead;
    State state;
    State lastState;
    uint8_t lastuid[SENT_UID_LENGTH];
    uint8_t readFailures;
    uint8_t loopCount;
};

DoorClient::DoorClient()
  : dbgPort(SSerialRX, SSerialTX),
    debugPort(&dbgPort),
    bus(SSerialTxControl),
    statusRing(RING_PIN, NUMPIXELS),
    speaker(SPEAKER_PIN),
    doorLatch(LATCH_PIN),
    superSerial(&bus, ADDR_CLIENT_DEFAULT),
    alarmButton(false),
#ifdef MOD_DOOR_SWITCH
    doorState(false),
#else
    doorState(true),
#endif
    doorBell(true),
    lastIDSend(0),
    lastHeartBeat(0),
    lastRead(0),
    state(State::Initializing),
    lastState(State::Unknown),
    lastuid{0},
    readFailures(0),
    loopCount(0)  {
}

void DoorClient::Setup()  {
  // Initialize debug port and pass references
  watchdogSetup();
  dbgPort.begin(DEBUG_BAUD);
  superSerial.SetDebugPort(debugPort);
  bus.SetDebugPort(debugPort);
  card_reader.SetDebugPort(debugPort);
  conf.SetDebugPort(debugPort);
  speaker.SetDebugPort(debugPort);
  conf.Init();

  Serial.begin(USB_SERIAL_BAUD);   //@TODO:  What is this doing here?
  LOG_INFO(F("\r\n\r\n"));
  LOG_INFO(F("########################################\r\n"));
  LOG_INFO(F("#            Start Program             #\r\n"));
  LOG_INFO(F("########################################\r\n"));

  // Set input pins
  pinMode(DOOR_SWITCH_PIN, INPUT_PULLUP);
  pinMode(ALARM_BUTTON_PIN, INPUT_PULLUP);
  pinMode(DOOR_BELL_PIN, INPUT_PULLUP);

  #ifdef MOD_DOOR_SWITCH
  doorState = digitalRead(DOOR_SWITCH_PIN);
  #endif

  doorLatch.Lock();  // In case the program crashed, make sure door doesn't stay unlocked

  if (FORCE_CLIENT_ADDRESS)  {
    conf.SetAddress(FORCED_CLIENT_ADDRESS);
    conf.SaveCurrentConfig();
  }

  const uint8_t address = conf.GetAddress();
  superSerial.SetAddress(address);

  LOG_INFO(F("Address: "));
  LOG_INFO(address);
  LOG_INFO(F("\r\n"));
  readout.Print("Initializing...");

  #ifdef MOD_NFC_READER
  if(!card_reader.start())  {
    statusRing.SetMode(conf.GetErrorLightSequence());
    readout.Print("NFC Reader      not detected!");
  }
  else
  #endif
  {
    statusRing.SetMode(conf.GetDefaultLightSequence());
    speaker.Play(conf.GetStartTune());
    state = State::Ready;
  }

  // notify server that client has started
  superSerial.QueueMessage(F_CLIENT_START, nullptr, 0);
}

void DoorClient::Loop()  {
  if (loopCount++ == 0)
    LOG_DEBUG(F("."));
  wdt_reset();
  LOG_DUMP(F("Free RAM: "));
  LOG_DUMP(freeRam());
  LOG_DUMP (F("\r\n"));
  if (state != lastState)  {
    lastState = state;
    LOG_INFO(F("State changed to: "));
    LOG_INFO(static_cast<uint8_t>(state));
    LOG_INFO(F("\r\n"));
  }
  const uint32_t currentMillis = millis();
  switch(state)
  {
    case State::Ready:
      RunReady(currentMillis);
      if (!RunWaitSend(currentMillis))  {
        return;
      }
      RunUnaddressed();
      RunNoServer();
      break;

    case State::WaitSend:
      if (!RunWaitSend(currentMillis))  {
        return;
      }
      RunUnaddressed();
      RunNoServer();
      break;

    case State::Unaddressed:
      RunUnaddressed();
      RunNoServer();
      break;

    case State::NoServer:
      RunNoServer();
      break;

    default:
      break;
  }
  RunAlways();
}

void DoorClient::RunReady(uint32_t currentMillis)  {
  #ifdef MOD_NFC_READER
  if ((currentMillis - lastRead ) > NFC_READ_INTERVAL &&
      (currentMillis - lastIDSend) > ID_SEND_INTERVAL)  {
    CheckReader();
    lastRead = currentMillis;
  }
  #endif
  CheckInputs();
}

// Returns false when contact with the server was lost; the rest of that loop pass is then skipped.
bool DoorClient::RunWaitSend(uint32_t currentMillis)  {
  if (!doorState && !doorLatch.HoldingOpen() && !doorLatch.Locked())  {
    LOG_DEBUG(F("Door opened, re-latching\r\n"));
    doorLatch.Lock();
  }
  if (currentMillis - lastHeartBeat > HEARTBEAT_TIMEOUT)  {
    //Set LEDS and LCD to indicate loss of communication
    LOG_ERROR(F("Lost contact with server!\r\n"));
    readout.Print("  Lost Contact    With  Server  ");
    statusRing.SetMode(conf.GetErrorLightSequence());
    state = State::NoServer;
    return false;
  }
  return true;
}

void DoorClient::RunUnaddressed()  {
  superSerial.Update();
  if (!superSerial.DataQueued()) {
    state = State::Ready;
  }
}

void DoorClient::RunNoServer()  {
  if (state == State::NoServer)  {
    superSerial.Update();
  }
  if (!superSerial.NewMessage())  {
    return;
  }
  if (state == State::NoServer)  {
    LOG_DEBUG(F("Contact with server re-established\r\n"));
    //reset lights to idle
    statusRing.SetMode(conf.GetDefaultLightSequence());
    superSerial.QueueMessage(F_CLIENT_START, nullptr, 0);
  }
  state = State::WaitSend;
  ProcessMessage();
}

void DoorClient::RunAlways()  {
  speaker.Update();
  statusRing.Update();
  doorLatch.Update();
}

void DoorClient::CheckReader()  {
  LOG_DUMP(F("Checking NFC Reader\r\n"));
  // poll() clears and may fill UID_BUFFER_SIZE bytes; only SENT_UID_LENGTH are sent.
  uint8_t uid[UID_BUFFER_SIZE] = {0};
  uint8_t id_length = 0;

  uint8_t result = card_reader.poll(uid, &id_length);
  while (result == POLL_FAILED)  {
    if (++readFailures > MAX_READ_FAILURES)  {
      LOG_DEBUG(F("NFC read failed 3 times.  Commiting suicide.\r\n"));
      for (;;)  {
        // hang until the watchdog resets the board (this is probably not the best thing)
      }
    }
    result = card_reader.poll(uid, &id_length);
  }

  readFailures = 0;   //reset failure counter on successful read
  if (result == POLL_CARD_READ)  {
    SendScannedID(uid);
  }
}

void DoorClient::SendScannedID(const uint8_t* uid)  {
  bool sameID = true;
  for (uint8_t i = 0; i < SENT_UID_LENGTH; i++)  {
    if (uid[i] != lastuid[i]){
      sameID = false;
      break;
    }
  }
  #if LOG_LVL>2
  LOG_INFO(F("Scanned ID: "));
  for(uint8_t i=0; i<SENT_UID_LENGTH; i++)  {
    LOG_INFO(uid[i]);
    LOG_INFO(F(" "));
  }
  LOG_INFO(F("\r\n"));
  #endif
  if (!sameID || millis() - lastIDSend > SAME_ID_SEND_INTERVAL) {
    superSerial.QueueMessage(F_SEND_ID, uid, SENT_UID_LENGTH);
    state = State::WaitSend;
    lastIDSend = millis();
    statusRing.SetMode(conf.GetWaitLightSequence());
    arrayCopy(uid, lastuid, SENT_UID_LENGTH, 0);
    LOG_DUMP(F("Sending scanned ID.\r\n"));
  }
  else  {
    LOG_DEBUG(F("Not re-sending same ID more than once in configured timeout.\r\n"));
  }
}

void DoorClient::ProcessMessage()  {
  Message msg = superSerial.GetMessage();

  //reset heartbeat timeout
  lastHeartBeat = millis();

  // If address is not set, ignore all functions other than setting address
  if (state == State::Unaddressed && msg.function != F_SET_CONFIG)  {
    return;
  }
  //Process functions
  LOG_INFO(F("Got Message: "));
  switch(msg.function)
  {
    case F_HEARTBEAT:
      // Only resets lastHeartBeat (above). This case used to fall through
      // into F_SET_CONFIG and apply stale payload bytes as configuration.
      LOG_INFO(F("Heartbeat Ping\r\n"));
      break;

    case F_SET_CONFIG:
      SetConfig(msg);
      break;

    case F_DENY_CARD:
      LOG_INFO(F("Card Denied\r\n"));
      statusRing.SetMode(conf.GetDenyLightSequence());
      break;

    case F_UNLOCK_DOOR:
      UnlockDoor(msg);
      break;

    case F_LOCK_DOOR:
      LOG_INFO(F("Lock Door\r\n"));
      doorLatch.Lock();
      break;

    case F_PLAY_TUNE:
    {
      LOG_INFO(F("Play Tune\r\n"));
      struct tune userTune;
      if (ParseTune(msg, 0, &userTune))  {
        speaker.Play(userTune);
      }
      break;
    }
    case F_SET_LIGHTS:
    {
      LOG_INFO(F("Set Lights\r\n"));
      struct lightMode newMode;
      if (ParseLightMode(msg, 0, &newMode))  {
        statusRing.SetMode(newMode);
      }
      break;
    }
    case F_SET_LCD:
    {
      LOG_INFO(F("Set LCD\r\n"));
      char printString[MAX_PAYLOAD_SIZE + 1];
      ParseLcdText(msg, printString, sizeof(printString));
      readout.Print(printString);
      break;
    }

    default:
      LOG_WARNING(F("Unrecognized Command: "));
      LOG_WARNING(msg.function);
      LOG_WARNING(F("\r\n"));
  }
}

void DoorClient::SetConfig(const Message& msg)  {
  LOG_INFO(F("Set Config:"));
  if (msg.length == 0)  {
    LOG_INFO(F("Missing configuration identifier\r\n"));
    return;
  }
  switch(msg.payload[0])
  {
    case CONFIG_ADDRESS:
      SetAddress(msg);
      break;

    case CONFIG_START_TUNE:
    {
      LOG_INFO(F("Start Tune\r\n"));
      struct tune temp;
      if (ParseTune(msg, 1, &temp))  {
        conf.SetStartTune(temp);
        conf.SaveCurrentConfig();
      }
      break;
    }

    case CONFIG_DEFAULT_LIGHTS:
    case CONFIG_WAIT_LIGHTS:
    case CONFIG_ERROR_LIGHTS:
    case CONFIG_UNLOCK_LIGHTS:
    case CONFIG_DENY_LIGHTS:
      SetLightPattern(msg);
      break;

    default:
      LOG_INFO(F("Invalid configuration identifier\r\n"));
      break;
  }
}

void DoorClient::SetAddress(const Message& msg)  {
  uint8_t newAddress;
  if (!ParseAddress(msg, 1, &newAddress))  {
    LOG_INFO(F("Invalid address\r\n"));
    return;
  }
  LOG_INFO(F("Address:"));
  LOG_INFO(newAddress);
  LOG_INFO(F("\r\n"));
  conf.SetAddress(newAddress);
  conf.SaveCurrentConfig();
  superSerial.SetAddress(newAddress);
}

void DoorClient::SetLightPattern(const Message& msg)  {
  struct lightMode newMode;
  if (!ParseLightMode(msg, 1, &newMode))  {
    LOG_INFO(F("Light pattern too short\r\n"));
    return;
  }
  switch (msg.payload[0])  {
    case CONFIG_DEFAULT_LIGHTS:
      LOG_INFO(F("Default Light Pattern\r\n"));
      conf.SetDefaultLightSequence(newMode);
      break;
    case CONFIG_WAIT_LIGHTS:
      LOG_INFO(F("Wait Light Pattern\r\n"));
      conf.SetWaitLightSequence(newMode);
      break;
    case CONFIG_ERROR_LIGHTS:
      LOG_INFO(F("Error Light Pattern\r\n"));
      conf.SetErrorLightSequence(newMode);
      break;
    case CONFIG_UNLOCK_LIGHTS:
      LOG_INFO(F("Unlock Light Pattern\r\n"));
      conf.SetUnlockLightSequence(newMode);
      break;
    default:
      LOG_INFO(F("Deny Light Pattern\r\n"));
      conf.SetDenyLightSequence(newMode);
      break;
  }
  conf.SaveCurrentConfig();
}

void DoorClient::UnlockDoor(const Message& msg)  {
  LOG_INFO(F("Unlock Door\r\n"));
  uint16_t seconds;
  if (!ParseUnlockSeconds(msg, &seconds))  {
    LOG_INFO(F("Unlock without duration ignored\r\n"));
    return;
  }
  if (doorState)  {
    LOG_DEBUG(F("Unlocking for "));
    LOG_DEBUG(seconds);
    LOG_DEBUG(F(" seconds.\r\n"));
    doorLatch.Unlock(seconds);
  }
  else  {
    LOG_DEBUG(F("Door Open, so not unlatching\r\n"));
  }
  statusRing.SetMode(conf.GetUnlockLightSequence());
}

void DoorClient::QueueInputChange(byte function, bool value)  {
  const byte payload[1] = {value};
  superSerial.QueueMessage(function, payload, 1);
  state = State::WaitSend;
}

void DoorClient::CheckInputs()  {
  if(digitalRead(ALARM_BUTTON_PIN) != alarmButton)  {
    alarmButton = !alarmButton;
    if (alarmButton)  {
      LOG_INFO(F("Arm Alarm Button Pressed\r\n"));
      QueueInputChange(F_ALARM_BUTTON, alarmButton);
    }
    return;
  }

  #ifdef MOD_DOOR_SWITCH
  if(digitalRead(DOOR_SWITCH_PIN) != doorState)  {
    LOG_INFO(F("Door State Changed\r\n"));
    doorState = !doorState;
    QueueInputChange(F_DOOR_STATE, doorState);
    return;
  }
  #endif

  #ifdef MOD_DOORBELL
  if(digitalRead(DOOR_BELL_PIN) != doorBell)  {
    doorBell = !doorBell;
    if (doorBell)  {
      LOG_INFO(F("Door Bell Pressed\r\n"));
      QueueInputChange(F_DOOR_BELL, doorBell);

      //Temporary hard-coded doorbell
      struct tune testA = {26, {0x35,0x00,0x35,0x00,0x35,0x00,0x31,0x00,0x35,0x00,0x38,0x00,0x20},
                               {0x06,0x01,0x06,0x06,0x06,0x06,0x06,0x01,0x06,0x06,0x0b,0x11,0x0b}};
      struct lightMode testL;
      SetLightMode(&testL, M_FLASH, PackColor(120,0,120), PackColor(120,120,120), 200, 3000);
      readout.Print("    You rang?                   ");
      speaker.Play(testA);
      statusRing.SetMode(testL);
    }
    return;
  }
  #endif
}

DoorClient& Client()  {
  static DoorClient client;
  return client;
}

}  // namespace

void setup()  {
  Client().Setup();
}

void loop()  {
  Client().Loop();
}

ISR(WDT_vect) // Watchdog timer interrupt.
{
  //Put any future freeze debugging code here
}
