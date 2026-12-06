#include <Arduino.h>
#include <stdio.h>
#include <stdlib.h>

/*
 * ESP32 双一体化伺服轮 USB 控制固件
 *
 * 轮子接口(每轮, 胶壳 A1501-H08):
 *   黄=VCC  绿=GND  蓝=FG转速反馈  灰=PWM调速(25kHz, 2-99%)
 *   白=FR正反转  棕=BREAK刹车(高=运行, 低=刹车)  黑KEY1/2=悬空
 *
 * 接线:
 *   左轮: 灰→GPIO25  白→GPIO26  棕→GPIO27(+10k下拉到GND)  蓝(可选)→GPIO18
 *   右轮: 灰→GPIO32  白→GPIO33  棕→GPIO21(+10k下拉到GND)  蓝(可选)→GPIO19
 *   电源: 黄→电池正  绿→电池负; 电池负极必须与 ESP32 GND 共地
 *
 * 串口协议(115200, 一行一条): l±n r±n | f n | b n | m L,R | s | x | ? | h
 * 安全: 超过 1s 未收到命令自动刹车
 */

// ---------- 引脚(非strapping、复位无内部上拉, 可安全输出) ----------
static const uint8_t PIN_L_PWM = 25;
static const uint8_t PIN_L_FR  = 26;
static const uint8_t PIN_L_BRK = 27;
static const uint8_t PIN_L_FG  = 18;
static const uint8_t PIN_R_PWM = 32;
static const uint8_t PIN_R_FR  = 33;
static const uint8_t PIN_R_BRK = 21;
static const uint8_t PIN_R_FG  = 19;

// 校准: 若某轮实际转向与预期相反, 把对应项改成 true
static const bool LEFT_REVERSED  = false;
static const bool RIGHT_REVERSED = false;

static const uint32_t PWM_FREQ = 25000;   // 手册要求 25kHz
static const uint8_t  PWM_BITS = 10;      // 25.6MHz < 80MHz LEDC 时钟, 合法
static const uint16_t PWM_MAX  = (1u << PWM_BITS) - 1;
static const uint32_t BAUD = 115200;
static const uint32_t FAILSAFE_MS = 1000;

struct Motor {
  uint8_t pwm, fr, brk;
  bool reversed;
};
static const Motor M_L = {PIN_L_PWM, PIN_L_FR, PIN_L_BRK, LEFT_REVERSED};
static const Motor M_R = {PIN_R_PWM, PIN_R_FR, PIN_R_BRK, RIGHT_REVERSED};

// ---------- LEDC 兼容层: core 3.x 用 ledcAttach, 2.x 用 ledcSetup/ledcAttachPin ----------
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
static void pwmInitPin(uint8_t pin) { ledcAttach(pin, PWM_FREQ, PWM_BITS); }
static void pwmSet(uint8_t pin, uint16_t duty) { ledcWrite(pin, duty); }
#else
static uint8_t chOf[40];
static void pwmInitPin(uint8_t pin) {
  static uint8_t next = 0;
  ledcSetup(next, PWM_FREQ, PWM_BITS);
  ledcAttachPin(pin, next);
  chOf[pin] = next++;
}
static void pwmSet(uint8_t pin, uint16_t duty) { ledcWrite(chOf[pin], duty); }
#endif

// ---------- FG 转速反馈(脉冲计数, CHANGE 计边沿, 正负极性都兼容) ----------
static volatile uint32_t fgCountL = 0, fgCountR = 0;
static void IRAM_ATTR isrFgLeft()  { fgCountL++; }
static void IRAM_ATTR isrFgRight() { fgCountR++; }
static uint32_t fgHzL = 0, fgHzR = 0;
static uint32_t fgLastMs = 0, fgLastL = 0, fgLastR = 0;

static void fgSample() {
  uint32_t now = millis();
  if (now - fgLastMs < 1000) return;
  uint32_t cL = fgCountL, cR = fgCountR;
  // 每个脉冲 2 个边沿, 故乘 500 而不是 1000
  fgHzL = (cL - fgLastL) * 500 / (now - fgLastMs);
  fgHzR = (cR - fgLastR) * 500 / (now - fgLastMs);
  fgLastL = cL; fgLastR = cR; fgLastMs = now;
}

// ---------- 电机控制 ----------
static int clamp100(int v) { return v < -100 ? -100 : (v > 100 ? 100 : v); }

static void motorSetup(const Motor& m) {
  pinMode(m.brk, OUTPUT);
  digitalWrite(m.brk, LOW);          // 上电即刹车
  pinMode(m.fr, OUTPUT);
  digitalWrite(m.fr, LOW);
  pwmInitPin(m.pwm);
  pwmSet(m.pwm, 0);
}

// speed: 0=停止刹车, ±1..100 带方向
static void motorSet(const Motor& m, int speed) {
  speed = clamp100(speed);
  if (speed == 0) {
    digitalWrite(m.brk, LOW);       // 先刹车再清 PWM
    pwmSet(m.pwm, 0);
    return;
  }
  digitalWrite(m.fr, ((speed > 0) != m.reversed) ? HIGH : LOW);
  int mag = speed > 0 ? speed : -speed;
  // 手册规定有效占空比 2-99%, 1..100 线性映射到 2..99%
  uint16_t pct = (uint16_t)(2 + (mag - 1) * 97 / 99);
  pwmSet(m.pwm, (uint32_t)PWM_MAX * pct / 100);
  digitalWrite(m.brk, HIGH);        // 解除刹车, 电机运行
}

// ---------- 命令处理 ----------
static int cmdL = 0, cmdR = 0;       // 当前速度给定 (-100..100)
static uint32_t lastCmdMs = 0;

static void drive(int l, int r) {
  cmdL = clamp100(l);
  cmdR = clamp100(r);
  motorSet(M_L, cmdL);
  motorSet(M_R, cmdR);
}

static void printUsage() {
  Serial.println("命令: l±n r±n | f n | b n | m L,R | s 停 | x 自检 | ? 状态 | h 心跳");
}

static void printStatus() {
  Serial.printf("[st] L:%+d R:%+d fgL:%uHz fgR:%uHz\n", cmdL, cmdR, fgHzL, fgHzR);
}

static void selfTest() {
  Serial.println("[自检] 左轮 正转 30%");
  motorSet(M_L, 30);
  delay(1500);
  Serial.println("[自检] 左轮 反转 30%");
  motorSet(M_L, -30);
  delay(1500);
  motorSet(M_L, 0);
  Serial.println("[自检] 右轮 正转 30%");
  motorSet(M_R, 30);
  delay(1500);
  Serial.println("[自检] 右轮 反转 30%");
  motorSet(M_R, -30);
  delay(1500);
  motorSet(M_R, 0);
  cmdL = cmdR = 0;
  lastCmdMs = millis();
  Serial.println("[自检] 完成");
}

static void handleLine(char* s) {
  char c = s[0];
  if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  char* endp = nullptr;
  long v = strtol(s + 1, &endp, 10);
  bool hasNum = (endp != s + 1);
  lastCmdMs = millis();

  switch (c) {
    case 'l':
      if (hasNum) { drive((int)v, cmdR); Serial.println("ok"); return; }
      break;
    case 'r':
      if (hasNum) { drive(cmdL, (int)v); Serial.println("ok"); return; }
      break;
    case 'f':
      if (hasNum) { drive((int)v, (int)v); Serial.println("ok"); return; }
      break;
    case 'b':
      if (hasNum) { drive((int)-v, (int)-v); Serial.println("ok"); return; }
      break;
    case 'm': {
      int a = 0, b = 0;
      if (sscanf(s + 1, "%d,%d", &a, &b) == 2) { drive(a, b); Serial.println("ok"); }
      else printUsage();
      return;
    }
    case 's':
      drive(0, 0);
      Serial.println("ok");
      return;
    case 'h':
      Serial.println("ok");
      return;
    case 'x':
      selfTest();
      return;
    case '?':
      printStatus();
      return;
  }
  printUsage();
}

// ---------- 主程序 ----------
static char rxBuf[32];
static uint8_t rxLen = 0;

void setup() {
  Serial.begin(BAUD);
  motorSetup(M_L);
  motorSetup(M_R);

  pinMode(PIN_L_FG, INPUT_PULLUP);  // FG 若为开漏输出需要上拉, 推挽输出也兼容
  pinMode(PIN_R_FG, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_L_FG), isrFgLeft, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_R_FG), isrFgRight, CHANGE);

  Serial.println();
  Serial.println("== ESP32 双伺服轮 USB 控制 ==");
  printUsage();
  Serial.println("[提示] 收到命令前两轮保持刹车; 1s 无命令自动刹车");
}

void loop() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (rxLen > 0) {
        rxBuf[rxLen] = 0;
        handleLine(rxBuf);
        rxLen = 0;
      }
    } else if (rxLen < sizeof(rxBuf) - 1) {
      rxBuf[rxLen++] = c;
    } else {
      rxLen = 0;                     // 超长行丢弃
    }
  }

  fgSample();

  if ((cmdL != 0 || cmdR != 0) && millis() - lastCmdMs > FAILSAFE_MS) {
    drive(0, 0);
    Serial.println("[failsafe] 超时无命令, 已刹车");
  }
}
