/*
 * carctl.c — 电脑端键盘→USB串口 控制端 (Linux / macOS / Termux)
 *
 * 编译:  cc -O2 -o carctl carctl.c
 * 用法:  ./carctl /dev/ttyUSB0        (设备名也可能是 /dev/ttyACM0、/dev/cu.usbserial-*)
 *
 * 按键:  w 前进 | x 后退 | a/d 原地转向 | s 或空格 停止
 *        0-9 速度档(0-90%) | ? 查询状态 | q / Ctrl-C 退出
 *
 * 运行期间每 400ms 重发一次运动命令作为心跳 (固件 1s 收不到命令会自动刹车)。
 * 退出时自动发送停止命令。
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <sys/select.h>

#define HEARTBEAT_MS 400

static int ser = -1;
static int speedPct = 50;   /* 速度档 0-90% */
static int vl = 0, vr = 0;  /* 当前目标轮速 */
static int64_t lastSentMs = 0;
static struct termios tioSaved;
static int tioRaw = 0;
static volatile sig_atomic_t gotSignal = 0;

static void onSignal(int sig) {
  (void)sig;
  gotSignal = 1;
}

static int64_t nowMs(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sendLine(const char* s) {
  if (write(ser, s, strlen(s)) < 0)
    fprintf(stderr, "[carctl] 串口写入失败\n");
}

static void sendMotion(void) {
  char line[32];
  int n = snprintf(line, sizeof line, "m%d,%d\n", vl, vr);
  if (n > 0 && write(ser, line, (size_t)n) < 0)
    fprintf(stderr, "[carctl] 串口写入失败\n");
  lastSentMs = nowMs();
}

static void restoreAndStop(void) {
  if (ser >= 0) {
    sendLine("s\n");
    tcdrain(ser);  /* 确保停止命令发出去再关闭串口 */
    close(ser);
    ser = -1;
  }
  if (tioRaw) {
    tcsetattr(STDIN_FILENO, TCSANOW, &tioSaved);
    tioRaw = 0;
  }
}

static int applySpeed(int v) {
  if (v > 0) return speedPct;
  if (v < 0) return -speedPct;
  return 0;
}

int main(int argc, char** argv) {
  if (argc != 2) {
    fprintf(stderr, "用法: %s 串口设备  (如 /dev/cu.usbserial-1420 或 /dev/ttyUSB0)\n", argv[0]);
    return 1;
  }

  signal(SIGINT, onSignal);
  signal(SIGTERM, onSignal);
  signal(SIGHUP, onSignal);

  ser = open(argv[1], O_RDWR | O_NOCTTY | O_NONBLOCK);
  if (ser < 0) {
    fprintf(stderr, "打开 %s 失败: %s\n", argv[1], strerror(errno));
    return 1;
  }
  struct termios t;
  if (tcgetattr(ser, &t) != 0) { perror("tcgetattr"); restoreAndStop(); return 1; }
  cfmakeraw(&t);
  cfsetispeed(&t, B115200);
  cfsetospeed(&t, B115200);
  t.c_cflag |= CLOCAL | CREAD;
  t.c_cc[VMIN] = 1;
  t.c_cc[VTIME] = 0;
  if (tcsetattr(ser, TCSANOW, &t) != 0) { perror("tcsetattr"); restoreAndStop(); return 1; }

  if (isatty(STDIN_FILENO)) {
    if (tcgetattr(STDIN_FILENO, &tioSaved) != 0) { perror("tcgetattr(stdin)"); restoreAndStop(); return 1; }
    struct termios tr = tioSaved;
    tr.c_lflag &= ~(ICANON | ECHO | ISIG);
    tr.c_cc[VMIN] = 1;
    tr.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &tr);
    tioRaw = 1;
  }

  printf("[carctl] 串口 %s 已连接 (115200)。打开串口可能使 ESP32 复位, 稍等即好。\n", argv[1]);
  printf("[carctl] w前进 x后退 a左转 d右转 s停 0-9调速 ?状态 q退出\n");

  int nfds = (ser > STDIN_FILENO ? ser : STDIN_FILENO) + 1;
  lastSentMs = nowMs();

  while (!gotSignal) {
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(STDIN_FILENO, &rfds);
    FD_SET(ser, &rfds);

    int64_t waitMs = HEARTBEAT_MS;
    if (vl != 0 || vr != 0) {
      int64_t elapsed = nowMs() - lastSentMs;
      waitMs = elapsed >= HEARTBEAT_MS ? 0 : (HEARTBEAT_MS - elapsed);
    }
    struct timeval tv = {0, (int)(waitMs * 1000)};
    int r = select(nfds, &rfds, NULL, NULL, &tv);
    if (r < 0) {
      if (errno == EINTR) continue;
      perror("select");
      break;
    }
    if ((vl != 0 || vr != 0) && nowMs() - lastSentMs >= HEARTBEAT_MS) {
      sendMotion();  /* 基于单调时钟发心跳, 不会被串口回显或按键饿死 */
    }
    if (r == 0) continue;
    if (FD_ISSET(ser, &rfds)) {
      char b[256];
      ssize_t n = read(ser, b, sizeof b);
      if (n < 0) {
        if (errno != EAGAIN && errno != EINTR) { fprintf(stderr, "\n[carctl] 串口读取失败\n"); break; }
      } else if (n == 0) {
        fprintf(stderr, "\n[carctl] 串口已断开\n");
        break;
      } else {
        fwrite(b, 1, (size_t)n, stdout);
        fflush(stdout);
      }
    }
    if (FD_ISSET(STDIN_FILENO, &rfds)) {
      char c;
      if (read(STDIN_FILENO, &c, 1) != 1) break;
      switch (c) {
        case 'w': case 'W': vl = vr = speedPct; break;
        case 'x': case 'X': vl = vr = -speedPct; break;
        case 'a': case 'A': vl = -speedPct; vr = speedPct; break;
        case 'd': case 'D': vl = speedPct; vr = -speedPct; break;
        case 's': case 'S': case ' ': vl = vr = 0; break;
        case 'q': case 'Q': case 3:
          restoreAndStop();
          printf("\n[carctl] 已退出(已停止)\n");
          return 0;
        case '?':
          sendLine("?\n");
          continue;
        default:
          if (c >= '0' && c <= '9') {
            speedPct = (c - '0') * 10;
            printf("[carctl] 速度档 %d%%\n", speedPct);
            if (vl != 0 || vr != 0) {
              vl = applySpeed(vl);
              vr = applySpeed(vr);
              sendMotion();
              printf("[carctl] L=%d R=%d\n", vl, vr);
            }
          }
          continue;
      }
      sendMotion();
      printf("[carctl] L=%d R=%d\n", vl, vr);
    }
  }

  restoreAndStop();
  printf("\n[carctl] 已退出(已停止)\n");
  return 0;
}
