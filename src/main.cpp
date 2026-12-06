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

// 校准: 两轮对称装在车体两侧时物理镜像, 通常其中一侧需要改为 true
static const bool LEFT_REVERSED  = false;
static const bool RIGHT_REVERSED = false;

// 极性适配(若实测与默认相反, 改这里即可):
//   BRK_ACTIVE_LOW = true : 棕线低电平=刹车, 高电平=运行
//   PWM_INVERTED   = false: 占空比越大转速越快 (若 0%最快/100%停 则改 true)
static const bool BRK_ACTIVE_LOW = true;
static const bool PWM_INVERTED   = false;

static const uint32_t PWM_FREQ = 25000;   // 手册要求 25kHz
static const uint8_t  PWM_BITS = 10;      // 80MHz / 25kHz = 3200 >= 1024, 合法
static const uint16_t PWM_MAX  = (1u << PWM_BITS) - 1;
static const uint16_t PWM_MIN_DUTY = (uint32_t)PWM_MAX * 2 / 100;   // 2%
static const uint16_t PWM_MAX_DUTY = (uint32_t)PWM_MAX * 99 / 100;  // 99%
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

static uint8_t brkLevel(bool brake) {
  return (brake == BRK_ACTIVE_LOW) ? LOW : HIGH;
}

static uint16_t pwmRawDuty(uint16_t duty) {
  return PWM_INVERTED ? (PWM_MAX - duty) : duty;
}

static void motorSetup(const Motor& m) {
  digitalWrite(m.brk, brkLevel(true));  // 先锁存刹车电平再设输出, 避免毛刺
  pinMode(m.brk, OUTPUT);
  digitalWrite(m.fr, LOW);
  pinMode(m.fr, OUTPUT);
  pwmInitPin(m.pwm);
  pwmSet(m.pwm, pwmRawDuty(0));
}

// speed: 0=停止刹车, ±1..100 带方向
static void motorSet(const Motor& m, int speed) {
  speed = clamp100(speed);
  if (speed == 0) {
    digitalWrite(m.brk, brkLevel(true));  // 先刹车再清 PWM
    pwmSet(m.pwm, pwmRawDuty(0));
    return;
  }
  digitalWrite(m.fr, ((speed > 0) != m.reversed) ? HIGH : LOW);
  int mag = speed > 0 ? speed : -speed;
  // 手册规定有效占空比 2-99%, 1..100 线性映射到 PWM_MIN_DUTY..PWM_MAX_DUTY
  uint16_t duty = (uint16_t)(PWM_MIN_DUTY +
      (uint32_t)(mag - 1) * (PWM_MAX_DUTY - PWM_MIN_DUTY) / 99);
  pwmSet(m.pwm, pwmRawDuty(duty));
  digitalWrite(m.brk, brkLevel(false));   // 解除刹车, 电机运行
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

// 可中断延时: 自检期间收到任意串口字符立即急停中止
static bool waitInterruptible(uint32_t ms) {
  uint32_t start = millis();
  while (millis() - start < ms) {
    fgSample();
    if (Serial.available()) {
      while (Serial.available()) Serial.read();
      drive(0, 0);
      Serial.println("[自检] 收到串口输入, 已急停中止");
      return false;
    }
    delay(10);
  }
  return true;
}

static void selfTest() {
  drive(0, 0);
  Serial.println("[自检] 开始 (发任意字符可立即中止)");

  Serial.println("[自检] 左轮 正转 30%");
  drive(30, 0);
  if (!waitInterruptible(1500)) return;
  drive(0, 0);
  if (!waitInterruptible(500)) return;  // 换向前停顿, 避免电流冲击

  Serial.println("[自检] 左轮 反转 30%");
  drive(-30, 0);
  if (!waitInterruptible(1500)) return;
  drive(0, 0);
  if (!waitInterruptible(500)) return;

  Serial.println("[自检] 右轮 正转 30%");
  drive(0, 30);
  if (!waitInterruptible(1500)) return;
  drive(0, 0);
  if (!waitInterruptible(500)) return;

  Serial.println("[自检] 右轮 反转 30%");
  drive(0, -30);
  if (!waitInterruptible(1500)) return;
  drive(0, 0);

  lastCmdMs = millis();
  Serial.println("[自检] 完成");
}

static void handleLine(char* s) {
  char c = s[0];
  if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  char* endp = nullptr;
  long v = strtol(s + 1, &endp, 10);
  bool hasNum = (endp != s + 1);

  switch (c) {
    case 'l':
      if (hasNum) { lastCmdMs = millis(); drive((int)v, cmdR); Serial.println("ok"); return; }
      break;
    case 'r':
      if (hasNum) { lastCmdMs = millis(); drive(cmdL, (int)v); Serial.println("ok"); return; }
      break;
    case 'f':
      if (hasNum) { lastCmdMs = millis(); drive((int)v, (int)v); Serial.println("ok"); return; }
      break;
    case 'b':
      if (hasNum) { lastCmdMs = millis(); drive((int)-v, (int)-v); Serial.println("ok"); return; }
      break;
    case 'm': {
      int a = 0, b = 0;
      if (sscanf(s + 1, "%d,%d", &a, &b) == 2) {
        lastCmdMs = millis();
        drive(a, b);
        Serial.println("ok");
      } else {
        printUsage();
      }
      return;
    }
    case 's':
      lastCmdMs = millis();
      drive(0, 0);
      Serial.println("ok");
      return;
    case 'h':
      lastCmdMs = millis();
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
static bool rxOverflow = false;

void setup() {
  Serial.begin(BAUD);
  motorSetup(M_L);
  motorSetup(M_R);

  pinMode(PIN_L_FG, INPUT_PULLUP);  // 警告: 接 FG 前务必先用万用表确认非 5V 推挽输出!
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
      if (rxLen > 0 && !rxOverflow) {
        rxBuf[rxLen] = 0;
        handleLine(rxBuf);
      }
      rxLen = 0;
      rxOverflow = false;
    } else if (!rxOverflow) {
      if (rxLen < sizeof(rxBuf) - 1) {
        rxBuf[rxLen++] = c;
      } else {
        rxOverflow = true;           // 超长行整行丢弃, 防止残余尾部被误执行
      }
    }
  }

  fgSample();

  if ((cmdL != 0 || cmdR != 0) && millis() - lastCmdMs > FAILSAFE_MS) {
    drive(0, 0);
    Serial.println("[failsafe] 超时无命令, 已刹车");
  }
}
