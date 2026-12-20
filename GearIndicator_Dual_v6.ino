#include <Arduino.h>
#include <USB.h>                 // Arduino-Pico: Tools -> USB Stack -> Pico SDK
#include <pico/unique_id.h>
#include <string.h>
#include <stdlib.h>

// SimHub Standard Serial 1.4 + SimTools GameDash ASCII - RP2040 Gear Indicator.
// Protocol and USB identifiers match the supplied personal firmware export.
// No FastLED, NeoPixel or external Arduino library is required.

// Display reinstalled and each output verified on the assembled board.
constexpr bool HARDWARE_READY = true;
constexpr bool DISPLAY_ROTATED_180 = true;
// R-EXT = 1 kOhm. Preserve the user's last 85% setting (17 mA average).
// A full digit 8 has at most six segments on simultaneously.
// During a shift-LED pulse, reduce concurrent segments to three.
// User verified this load at display slider 50%, shift slider 20%.
// If desired, test 4 later ONLY if the real unit remains stable.
constexpr uint8_t MAX_DUTY_PERCENT = 85;
constexpr uint8_t MAX_SEGMENTS_WITH_SHIFT = 3;
constexpr uint8_t MAX_SHIFT_DUTY_PERCENT = 50; // hard ceiling per LED, not a rescaling
static_assert(MAX_DUTY_PERCENT <= 85, "Staggered segment PWM must remain <=85 percent");
static_assert(MAX_SEGMENTS_WITH_SHIFT <= 6, "Invalid concurrent segment limit");
constexpr uint32_t GAMEDASH_TIMEOUT_MS = 1500;
constexpr uint16_t GAMEDASH_NEUTRAL_MS = 180;
constexpr uint8_t GAMEDASH_BRIGHTNESS = 65;
constexpr uint8_t GAMEDASH_SHIFT_BRIGHTNESS = 10;
constexpr uint16_t SEGMENT_OUTPUTS = 0x007F, SHIFT_OUTPUTS = 0x0300;
// Spread the PWM edges of the active segments and shift LEDs evenly
// across a 4 ms cycle (250 Hz), rather than switching them all at once.
constexpr uint32_t PWM_PERIOD_US = 4000;
constexpr uint8_t GAMEDASH_SHIFT_PERCENT = 95;
constexpr uint8_t GAMEDASH_FLASH_HZ = 5;
// Allow SimHub to omit unchanged frames for several seconds.
constexpr uint32_t FRAME_TIMEOUT_MS = 10000;
constexpr uint32_t PACKET_TIMEOUT_MS = 250;
constexpr uint32_t BOOST_START_MS = 250;
constexpr uint8_t PIN_CLK=2, PIN_SDI=3, PIN_LE=4, PIN_OE=5;
constexpr uint8_t PIN_BOOST=6, PIN_FAULT=7;
constexpr uint8_t LED_COUNT=9;
constexpr uint8_t RGB_BYTES=LED_COUNT*3;
constexpr uint16_t DEVICE_VID=0x887D, DEVICE_PID=0xE86F;
const char DEVICE_USB_PRODUCT[]="SHd, Gear Indicator";
const char DEVICE_NAME[]="Gear Indicator";
const char DEVICE_PICTURE[]="https://simhubdash.com/devices/nopicture.png";
char deviceSerial[21]="GEAR"; // GEAR + 16 character unique flash ID (20 total)

// Virtual LED 1-7 -> visible A-G; LED 8-9 -> shiftlights.
const uint8_t normalMap[LED_COUNT] ={0,1,2,3,4,5,6,8,9};
// Verified front view (decimal point upper left):
// OUT0=D, OUT1=E, OUT2=F, OUT3=A, OUT4=B, OUT5=C, OUT6=G.
const uint8_t rotatedMap[LED_COUNT]={3,4,5,0,1,2,6,8,9};
uint16_t requestedMask=0, driverMask=0xFFFF;
uint8_t requestedBrightness=0, requestedShiftBrightness=0;
bool haveFrame=false, powered=false, faultLatched=false, faultTiming=false;
uint32_t lastFrame=0, powerStart=0, faultStart=0;
bool outputsEnabled=false;

enum Source : uint8_t { NO_SOURCE, SIMHUB_SOURCE, GAMEDASH_SOURCE };
Source source=NO_SOURCE;
// SimHub v1.6 sends a sustained request and four binary metadata bits
// in the otherwise unused G/B channels of the two red shift LEDs.
// A red-only packet continues to work with the old flashing plugin.
bool simhubLocalFlash=false;
uint8_t simhubFlashHz=5;
uint16_t simhubFlashMask=0;
uint32_t simhubFlashStart=0;
bool dashRunning=false, dashNeutralPending=false;
char dashRawGear='N', dashShownGear='N';
uint8_t dashRPM=0, dashBrightness=GAMEDASH_BRIGHTNESS, dashShiftBrightness=GAMEDASH_SHIFT_BRIGHTNESS;
uint16_t dashDelay=GAMEDASH_NEUTRAL_MS;
uint32_t dashNeutralStart=0;
bool asciiActive=false;
uint8_t asciiLen=0;
char asciiBuffer[64]={};

// Serial parser is non-blocking. Only a complete, validated RGB packet
// can change the requested LEDs. All identification replies use CR/LF.
enum RxState : uint8_t { SYNC, COMMAND, RGB_PAYLOAD, EMPTY_PAYLOAD, VENDOR_LENGTH, VENDOR_DATA };
RxState rxState=SYNC;
uint8_t syncBytes=0, commandPos=0, dataPos=0;
char command[6]={};
uint8_t data[RGB_BYTES+3]={};
uint16_t vendorRemaining=0;
uint32_t lastByteAt=0;

void latchDriver(uint16_t value) {
  if (value==driverMask) return;
  digitalWrite(PIN_LE,LOW);
  for (int bit=15; bit>=0; --bit) {
    digitalWrite(PIN_CLK,LOW);
    digitalWrite(PIN_SDI,(value >> bit)&1u);
    delayMicroseconds(2);
    digitalWrite(PIN_CLK,HIGH);
    delayMicroseconds(2);
  }
  digitalWrite(PIN_CLK,LOW);
  digitalWrite(PIN_LE,HIGH);
  delayMicroseconds(2);
  digitalWrite(PIN_LE,LOW);
  driverMask=value;
}

void powerOff() {
  digitalWrite(PIN_OE,HIGH);
  digitalWrite(PIN_BOOST,LOW);
  latchDriver(0);
  powered=false;
  faultTiming=false;
  outputsEnabled=false;
}

void resetParser() {
  rxState=SYNC;
  syncBytes=0;
  commandPos=0;
  dataPos=0;
  vendorRemaining=0;
}

bool blinkOn(uint32_t now, uint32_t started, uint8_t hz) {
  // 1 second contains an integer number of complete blink cycles.
  // This avoids overflow from elapsed*Hz on long-running sessions.
  const uint32_t offset=(uint32_t(now-started)%1000u);
  return ((offset*uint32_t(hz)*2u)/1000u & 1u)==0;
}

void acceptRGB() {
  const bool wasSimHub=source==SIMHUB_SOURCE;
  source=SIMHUB_SOURCE;
  dashRunning=false; dashNeutralPending=false;
  const uint8_t *map=DISPLAY_ROTATED_180 ? rotatedMap : normalMap;
  const uint8_t rate=(data[22]?1:0)|(data[23]?2:0)|(data[25]?4:0)|(data[26]?8:0);
  // Only treat metadata as valid when both red shift channels are nonzero
  // and identical, as produced by the paired v1.6 GearIndicator plugin.
  const bool local=rate && data[21] && data[21]==data[24];
  const uint32_t now=millis();
  if (local && (!wasSimHub || !simhubLocalFlash || rate!=simhubFlashHz ||
                !haveFrame || uint32_t(now-lastFrame)>=FRAME_TIMEOUT_MS)) {
    simhubFlashStart=now;
  }
  simhubLocalFlash=local;
  if (local) simhubFlashHz=rate;
  uint16_t mask=0;
  uint8_t brightness=0, shiftBrightness=0;
  for (uint8_t i=0; i<LED_COUNT; ++i) {
    // When using the local blink protocol, shift G/B carry flags, not light.
    // For ordinary/legacy LED packets preserve the largest RGB channel.
    uint8_t intensity=data[3*i];
    if (i<7 || !local) {
      if (data[3*i+1]>intensity) intensity=data[3*i+1];
      if (data[3*i+2]>intensity) intensity=data[3*i+2];
    }
    if (intensity) mask |= uint16_t(1u << map[i]);
    uint8_t &groupBrightness=(i<7) ? brightness : shiftBrightness;
    if (intensity>groupBrightness) groupBrightness=intensity;
  }
  requestedMask=mask;
  requestedBrightness=brightness;
  requestedShiftBrightness=shiftBrightness;
  simhubFlashMask=local ? (mask & SHIFT_OUTPUTS) : 0;
  lastFrame=now;
  haveFrame=true;
}

void updateSimHubBlink() {
  if (source!=SIMHUB_SOURCE || !simhubLocalFlash) return;
  requestedMask &= ~SHIFT_OUTPUTS;
  if (blinkOn(millis(),simhubFlashStart,simhubFlashHz))
    requestedMask |= simhubFlashMask;
}

// GameDash: printable ASCII, explicit start/end framing, no acknowledgments.
// !G3; or !G3,75,65,180,10; (gear, RPM %, display %, neutral ms, shift %)
// Older four-field telegrams remain valid, with a default 10% shift brightness.
// !OFF; blanks immediately. Whitespace at field boundaries is accepted.
// G=0/N/- neutral, R/-1/255 reverse, 1..9 forward. Decimal .0 and zero padding accepted.
bool parseUnsigned(const char *s, unsigned limit, unsigned &value) {
  while (*s==' ') ++s;
  if (*s<'0' || *s>'9') return false;
  unsigned v=0;
  while (*s>='0' && *s<='9') {
    unsigned digit=unsigned(*s++-'0');
    if (v>limit/10 || (v==limit/10 && digit>limit%10)) return false;
    v=v*10+digit;
  }
  // Accept a decimal fraction, rounding down to an integer. SimTools may
  // produce decimal strings. Reject non-digit trailing characters.
  if (*s=='.') {
    ++s;
    if (*s<'0' || *s>'9') return false;
    while (*s>='0' && *s<='9') ++s;
  }
  while (*s==' ') ++s;
  if (*s) return false;
  value=v;
  return true;
}

bool parseDashGear(const char *s, char &gear) {
  while (*s==' ') ++s;
  size_t len=strlen(s);
  while (len && s[len-1]==' ') --len;
  if (len==1 && (*s=='N' || *s=='n' || *s=='-')) { gear='N'; return true; }
  if (len==1 && (*s=='R' || *s=='r')) { gear='R'; return true; }
  if (*s=='-') {
    unsigned val;
    if (parseUnsigned(s+1,1,val) && val==1) { gear='R'; return true; }
    return false;
  }
  unsigned val;
  if (!parseUnsigned(s,255,val)) return false;
  if (val==255) gear='R';
  else if (val==0) gear='N';
  else if (val<=9) gear=char('0'+val);
  else return false;
  return true;
}

uint8_t dashSegmentMask(char gear) {
  const uint8_t digits[10]={0x40,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F};
  if (gear>='0' && gear<='9') return digits[gear-'0'];
  return gear=='R' ? 0x50 : 0x40;
}

void acceptDash(char gear, uint8_t rpm, uint8_t brightness, uint16_t neutralMs, uint8_t shiftBrightness) {
  uint32_t now=millis();
  bool newSession=source!=GAMEDASH_SOURCE || !dashRunning ||
                  uint32_t(now-lastFrame)>=GAMEDASH_TIMEOUT_MS;
  if (newSession) {
    dashShownGear=gear;
    dashNeutralPending=false;
  }
  dashRawGear=gear;
  dashRPM=rpm;
  dashBrightness=brightness;
  dashShiftBrightness=shiftBrightness;
  dashDelay=neutralMs;
  if (gear!='N') {
    dashShownGear=gear;
    dashNeutralPending=false;
  } else if (dashShownGear!='N' && !dashNeutralPending) {
    dashNeutralStart=now;
    dashNeutralPending=true;
  }
  source=GAMEDASH_SOURCE;
  dashRunning=true;
  lastFrame=now;
  haveFrame=true;
}

void acceptAscii() {
  if (!strcmp(asciiBuffer,"OFF")) {
    source=GAMEDASH_SOURCE;
    dashRunning=false; dashNeutralPending=false;
    requestedMask=0; requestedBrightness=0; requestedShiftBrightness=0;
    haveFrame=true; lastFrame=millis();
    return;
  }
  if (asciiBuffer[0]!='G') return;
  char *parts[5]={asciiBuffer+1,nullptr,nullptr,nullptr,nullptr};
  unsigned count=1;
  for (char *p=asciiBuffer+1; *p; ++p) {
    if (*p==',') {
      if (count>=5) return;
      *p=0; parts[count++]=p+1;
    }
  }
  char gear; unsigned rpm=0, brightness=GAMEDASH_BRIGHTNESS, neutralMs=GAMEDASH_NEUTRAL_MS, shiftBrightness=GAMEDASH_SHIFT_BRIGHTNESS;
  if (!parseDashGear(parts[0],gear)) return;
  if (count>=2 && !parseUnsigned(parts[1],100,rpm)) return;
  if (count>=3 && !parseUnsigned(parts[2],100,brightness)) return;
  if (count>=4 && !parseUnsigned(parts[3],500,neutralMs)) return;
  if (count>=5 && !parseUnsigned(parts[4],100,shiftBrightness)) return;
  acceptDash(gear,uint8_t(rpm),uint8_t(brightness),uint16_t(neutralMs),uint8_t(shiftBrightness));
}

void updateDash() {
  if (source!=GAMEDASH_SOURCE || !dashRunning) return;
  uint32_t now=millis();
  if (uint32_t(now-lastFrame)>=GAMEDASH_TIMEOUT_MS) {
    requestedMask=0; requestedBrightness=0; requestedShiftBrightness=0;
    dashRunning=false; dashNeutralPending=false;
    return;
  }
  // Release pending neutral independent of reception of another packet.
  if (dashNeutralPending && uint32_t(now-dashNeutralStart)>=dashDelay) {
    dashShownGear='N'; dashNeutralPending=false;
  }
  const uint8_t *map=DISPLAY_ROTATED_180 ? rotatedMap : normalMap;
  uint16_t virtualMask=dashSegmentMask(dashShownGear);
  if (dashRawGear>='1' && dashRawGear<='9' && dashRPM>=GAMEDASH_SHIFT_PERCENT &&
      ((now/(500u/GAMEDASH_FLASH_HZ))&1u)==0)
    virtualMask|=0x180;
  requestedMask=0;
  requestedBrightness=uint8_t((uint32_t(dashBrightness)*255+50)/100);
  requestedShiftBrightness=uint8_t((uint32_t(dashShiftBrightness)*255+50)/100);
  if (!requestedBrightness) virtualMask &= ~uint16_t(0x7F);
  if (!requestedShiftBrightness) virtualMask &= ~uint16_t(0x180);
  for (uint8_t i=0;i<LED_COUNT;++i)
    if (virtualMask&(1u<<i)) requestedMask|=uint16_t(1u<<map[i]);
}

void dispatchCommand() {
  if (!strcmp(command,"sleds")) {
    rxState=RGB_PAYLOAD;
    dataPos=0;
    return;
  }
  if (!strcmp(command,"smatx") || !strcmp(command,"sfans") || !strcmp(command,"smoto")) {
    // These functions are reported as disabled. Consume their empty trailer.
    rxState=EMPTY_PAYLOAD;
    dataPos=0;
    return;
  }
  if (!strcmp(command,"vendo")) {
    // Optional vendor payload is consumed, but unused by this device.
    rxState=VENDOR_LENGTH;
    dataPos=0;
    vendorRemaining=0;
    return;
  }
  if      (!strcmp(command,"proto")) Serial.println("SIMHUB_1.4");
  else if (!strcmp(command,"dname")) Serial.println(DEVICE_NAME);
  else if (!strcmp(command,"bname")) Serial.println("");
  else if (!strcmp(command,"dpict")) Serial.println(DEVICE_PICTURE);
  else if (!strcmp(command,"ddete")) Serial.println("1");
  else if (!strcmp(command,"sdete")) Serial.println("0");
  else if (!strcmp(command,"dtype")) Serial.println("1");
  else if (!strcmp(command,"ulock")) Serial.println("0,15000");
  else if (!strcmp(command,"snumb") || !strcmp(command,"rnumb")) Serial.println(deviceSerial);
  else if (!strcmp(command,"ledsc")) Serial.println("9");
  else if (!strcmp(command,"ledsl")) Serial.println("L0,L1,L2,L3,L4,L5,L6,L7,L8");
  else if (!strcmp(command,"butdc")) Serial.println("");
  else if (!strcmp(command,"matxc") || !strcmp(command,"fansc") || !strcmp(command,"motoc")) Serial.println("0");
  else if (!strcmp(command,"unloc")) Serial.println("Upload unlocked");
  // Unknown commands are ignored; no debug text on the SimHub port.
  resetParser();
}

void parseByte(uint8_t b) {
  lastByteAt=millis();
  switch (rxState) {
    case SYNC:
      if (asciiActive) {
        if (b==0xFF) { // binary sync can always interrupt incomplete ASCII
          asciiActive=false; asciiLen=0; syncBytes=1; break;
        }
        if (b=='!') { asciiLen=0; break; }
        if (b==';') {
          asciiBuffer[asciiLen]=0;
          asciiActive=false;
          acceptAscii();
          asciiLen=0; break;
        }
        if (b>=32 && b<=126 && asciiLen<sizeof(asciiBuffer)-1) {
          asciiBuffer[asciiLen++]=char(b);
        } else { asciiActive=false; asciiLen=0; }
        break;
      }
      if (b=='!' && syncBytes<3) {
        asciiActive=true; asciiLen=0; syncBytes=0; break;
      }
      if (b==0xFF) {
        if (syncBytes<6) ++syncBytes;
      } else {
        if (syncBytes>=3 && b>='a' && b<='z') {
          command[0]=char(b);
          commandPos=1;
          rxState=COMMAND;
        }
        syncBytes=0;
      }
      break;
    case COMMAND:
      if (b<'a' || b>'z') {
        resetParser();
        if (b==0xFF) syncBytes=1;
        break;
      }
      command[commandPos++]=char(b);
      if (commandPos==5) {
        command[5]='\0';
        dispatchCommand();
      }
      break;
    case RGB_PAYLOAD:
      data[dataPos++]=b;
      if (dataPos==sizeof(data)) {
        const bool valid=data[RGB_BYTES]==0xFF && data[RGB_BYTES+1]==0xFE && data[RGB_BYTES+2]==0xFD;
        if (valid) acceptRGB();
        // Keep any trailing FF bytes for re-synchronization after invalid data.
        uint8_t trailing=0;
        if (!valid) {
          for (int i=int(dataPos)-1; i>=0 && data[i]==0xFF && trailing<6; --i) ++trailing;
        }
        resetParser();
        syncBytes=trailing;
      }
      break;
    case EMPTY_PAYLOAD:
      if (b!=uint8_t(0xFF-dataPos)) {
        resetParser();
        if (b==0xFF) syncBytes=1;
      } else if (++dataPos==3) resetParser();
      break;
    case VENDOR_LENGTH:
      vendorRemaining=uint16_t((vendorRemaining<<8)|b);
      if (++dataPos==2) {
        if (vendorRemaining) rxState=VENDOR_DATA;
        else resetParser();
      }
      break;
    case VENDOR_DATA:
      if (--vendorRemaining==0) resetParser();
      break;
  }
}

void pollSerial() {
  if ((rxState!=SYNC || syncBytes || asciiActive) && uint32_t(millis()-lastByteAt)>=PACKET_TIMEOUT_MS) {
    resetParser(); asciiActive=false; asciiLen=0;
  }
  // Bound the work per loop so hardware supervision cannot be starved.
  for (uint16_t n=0; n<48 && Serial.available(); ++n) {
    int b=Serial.read();
    if (b>=0) parseByte(uint8_t(b));
  }
}

// Assign active segments evenly spaced phases. Every enabled segment
// receives the same duty cycle; the number of enabled outputs at any
// instant is bounded by ceil(activeCount * duty), up to rounding.
//
// Count the active bits first so numbers with fewer segments are spread
// evenly too. The integer phase spacing divides the cycle as evenly as
// possible. The very short latch transition does not assert extra outputs.
uint16_t staggerGroup(uint16_t activeMask, uint32_t onTime, uint32_t phaseUs) {
  if (!onTime || !activeMask) return 0;
  if (onTime >= PWM_PERIOD_US) return activeMask;
  uint8_t count=0;
  for (uint16_t remaining=activeMask; remaining; remaining &= uint16_t(remaining-1)) ++count;
  uint8_t index=0;
  uint16_t result=0;
  for (uint16_t remaining=activeMask; remaining; remaining &= uint16_t(remaining-1)) {
    const uint16_t bit=remaining & uint16_t(-int32_t(remaining));
    const uint32_t offset=uint32_t(index++)*PWM_PERIOD_US/count;
    const uint32_t localPhase=(phaseUs+PWM_PERIOD_US-offset)%PWM_PERIOD_US;
    if (localPhase<onTime) result |= bit;
  }
  return result;
}

// Limit the number of enabled segments during a shift pulse.
// Rotate which of the currently lit segments are skipped each PWM cycle,
// so no single segment is permanently favoured.
uint16_t rotatingLimit(uint16_t mask, uint8_t maxCount, uint32_t cycle) {
  uint8_t count=0;
  uint16_t bits[7]={};
  for (uint16_t remaining=mask; remaining; remaining &= uint16_t(remaining-1))
    bits[count++]=remaining & uint16_t(-int32_t(remaining));
  if (count<=maxCount) return mask;
  uint16_t result=0;
  uint8_t index=cycle%count;
  for (uint8_t n=0;n<maxCount;++n) {
    result |= bits[index++];
    if (index==count) index=0;
  }
  return result;
}

uint16_t pwmMaskAt(uint32_t phaseUs, uint32_t cycle=0) {
  const uint32_t segmentOn=(uint32_t(requestedBrightness)*MAX_DUTY_PERCENT*PWM_PERIOD_US)/(255u*100u);
  uint32_t shiftOn=(uint32_t(requestedShiftBrightness)*PWM_PERIOD_US)/255u;
  const uint32_t shiftCeiling=(MAX_SHIFT_DUTY_PERCENT*PWM_PERIOD_US)/100u;
  if (shiftOn>shiftCeiling) shiftOn=shiftCeiling;
  uint16_t shifts=staggerGroup(requestedMask & SHIFT_OUTPUTS,shiftOn,(phaseUs+PWM_PERIOD_US/4)%PWM_PERIOD_US);
  uint16_t display=staggerGroup(requestedMask & SEGMENT_OUTPUTS,segmentOn,phaseUs);
  if (shifts) display=rotatingLimit(display,MAX_SEGMENTS_WITH_SHIFT,cycle);
  return display | shifts;
}

void updateHardware() {
  uint32_t now=millis();
  const uint32_t timeout=source==GAMEDASH_SOURCE ? GAMEDASH_TIMEOUT_MS : FRAME_TIMEOUT_MS;
  bool fresh=haveFrame && uint32_t(now-lastFrame)<timeout;
  // A stale link clears the fault latch. An all-black frame alone does not.
  if (!fresh) faultLatched=false;
  const bool dashWantsShift=source==GAMEDASH_SOURCE && dashRunning &&
      dashRawGear>='1' && dashRawGear<='9' && dashRPM>=GAMEDASH_SHIFT_PERCENT && dashShiftBrightness;
  const bool wantsPower=requestedMask || (source==SIMHUB_SOURCE && simhubLocalFlash && simhubFlashMask) || dashWantsShift;
  if (!HARDWARE_READY || !fresh || faultLatched || !wantsPower) {
    if (powered) powerOff();
    return;
  }
  if (!powered) {
    latchDriver(0);
    digitalWrite(PIN_BOOST,HIGH);
    powered=true;
    powerStart=now;
  }
  if (digitalRead(PIN_FAULT)==LOW) {
    // Blank immediately; a persistent fault shuts down the boost and latches.
    digitalWrite(PIN_OE,HIGH);
    outputsEnabled=false;
    if (!faultTiming) { faultTiming=true; faultStart=now; }
    if (uint32_t(now-faultStart)>=20) {
      powerOff();
      faultLatched=true;
    }
    return;
  }
  faultTiming=false;
  if (uint32_t(now-powerStart)<BOOST_START_MS) return;
  // Shifting does not change the outputs until the latch is pulsed.
  // Keep the shared OE enabled; zero duty is represented by a zero mask.
  const uint32_t tick=micros();
  latchDriver(pwmMaskAt(tick%PWM_PERIOD_US,tick/PWM_PERIOD_US));
  if (!outputsEnabled) {
    digitalWrite(PIN_OE,LOW);
    outputsEnabled=true;
  }
}

void setup() {
  pinMode(PIN_OE,OUTPUT); digitalWrite(PIN_OE,HIGH);
  pinMode(PIN_BOOST,OUTPUT); digitalWrite(PIN_BOOST,LOW);
  pinMode(PIN_CLK,OUTPUT); digitalWrite(PIN_CLK,LOW);
  pinMode(PIN_SDI,OUTPUT); digitalWrite(PIN_SDI,LOW);
  pinMode(PIN_LE,OUTPUT); digitalWrite(PIN_LE,LOW);
  pinMode(PIN_FAULT,INPUT); // external pullup on PCB
  latchDriver(0);

  pico_get_unique_board_id_string(deviceSerial+4,17);
  // Use the Pico SDK USB API to replace the USB identity from the
  // exported AVR boards.txt; no Arduino board file modification needed.
  USB.disconnect();
  delay(250);
  USB.setVIDPID(DEVICE_VID,DEVICE_PID);
  USB.setManufacturer("DIY");
  USB.setProduct(DEVICE_USB_PRODUCT);
  USB.setSerialNumber(deviceSerial);
  Serial.begin(115200);
  USB.connect();
}

void loop() {
  pollSerial();
  updateDash();
  updateSimHubBlink();
  updateHardware();
}
