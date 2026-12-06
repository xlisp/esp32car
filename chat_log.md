
```
────────────────────────────────────────────────────────────
> 帮我看看这个电路和设计等做了有什么问题，修正一下？ 另外我的esp32已经买了，图片我也拍了 esp32_done.png 。你看看怎么最快跑起来？ 12v电源，我家里有usb
  ttl，示波器，万用表。你看看怎么最快跑起来这个小车。这个轮子也买了两个，万向轮还没买。

○ Thought for 2m 30s (The connected ESP32 is already recognized by macOS through its built-in serial interface, confirming that the drivers and USB cable are fully functional. External USB-TTL adapters are un...)
● Ran (ls -la /Users/xlisp/CppPro/esp32car && find /Users/xlisp/CppPro/esp32car -maxdepth 3 -not -path '*/.*')
● Explored 6 files (README.md, platformio.ini, main.cpp, +3)
… 6 more actions (2 searches, 4 commands: 1 failed) …
● Edited 4 files (platformio.ini, main.cpp, carctl.c, +1)
● Ran 2 commands (+1 · git status -s && git diff --stat) (ctrl+o to expand)
▸ Thought for 27s

  我看完你的设计、代码以及两张实物图（esp32_done.png 和 20261206-183702-7670.jpeg），帮你把电路设计、固件和上位机里发现的问题都排查并修正了。
  ──────
  一、你买的 ESP32 板子情况（好消息）

  看 esp32_done.png：

  • 这是 30-pin ESP32 DevKit V1（USB-C，板载 CH340C），而且 USB-C 口上方已经焊了两个 512（5.1kΩ）CC 电阻，支持 C-to-C 线直连 Mac。
  • 你电脑已经识别到了：/dev/cu.usbserial-1420 已经在线，说明驱动和线都没问题，不需要外接你家里的 USB-TTL（USB-TTL 以后若要折腾轮子自身的 UART 固件升级才可能用到）。
  • 你代码里用到的 8 个引脚（D25/D26/D27/D18、D32/D33/D21/D19）和 GND 在这块板子丝印上全都有，直接按丝印接就行。
  ──────
  二、电路与代码里发现的问题（均已修正）

  1. 电路与硬件风险（已更新到 README.md）

  • 胶壳接口不兼容：轮子是 A1501-H08（1.5mm 细间距 8P），原文档写“公对母杜邦线接轮子”实际插不进去；且黄(12V)、绿(GND)、蓝(FG)紧挨着，拿 2.54mm 杜邦针硬捅极易短路烧驱动。建议买 1.5mm 8P
  转接线，或直接剪掉胶壳剥皮用接线端子/焊接引出。
  • FG（蓝线）与信号线 5V 烧口风险：ESP32 GPIO 只耐 3.3V，不耐 5V。这类扫地机轮子有些 FG 是 5V 推挽输出，或者控制脚内部上拉到 5V。首次测试先不要接蓝线 FG；上 12V 后先用万用表测各信号脚对地电压：
      • 若 FG 输出 5V，接 ESP32 前必须加 10kΩ + 20kΩ 分压到 3.3V；
      • PWM/FR 建议各串一个 1kΩ 电阻做限流保护。
  • 12V 开关电源急刹反电动势：FOC 电刹车会把动能回馈到电源母线，普通 12V 开关电源不能吸收回馈电流，容易触发过压保护甚至烧电源。强烈建议在 12V 电源端并一个 470~1000µF / ≥25V
  电解电容，台面测试别从高速瞬间急刹/换向。
  • 阶段二供电冲突：以后用 LM2596 接 VIN 时，不要同时插电脑 USB，防止反灌。
  • 示波器安全提醒：台式示波器探头地夹子接大地（PE），只能夹在 GND（绿线 / ESP32 GND）上，绝对不要夹到 +12V 或信号线。

  2. 固件与上位机 Bug（已修复）

  • **platformio.ini**：CH340C 在 macOS 上用 921600 烧录经常超时/校验失败，已改为更稳的 460800。
  • **src/main.cpp**：
      1. 自检直接正反转切向 + 不可急停：原 selfTest() 从 +30% 直接切 -30% 且阻塞 delay(1500) 无法中断。已改为正反转之间停顿 500ms 防电流冲击，且自检期间发任意串口字符立即急停中止。
      2. 超长串口行残余误触发：原代码超 31 字节直接 rxLen = 0，会导致后半截垃圾字符被当成有效命令执行。已加 rxOverflow 整行丢弃。
      3. 无效指令也刷新看门狗：已改为只有合法运动/心跳指令才刷新 lastCmdMs。
      4. 增加极性适配开关：顶部新增 BRK_ACTIVE_LOW 和 PWM_INVERTED（因为不同批次扫地机轮子偶有反向 PWM 或高电平刹车，实测若不对改一行即可）；并优化上电顺序（先锁存刹车电平再设 OUTPUT，消除上电毛刺）。
  • **tools/carctl.c**（已用 cc -O2 -Wall -Wextra -Werror 编译通过）：
      1. 心跳被饿死 Bug：原 select() 仅在 r == 0 超时才发心跳，只要串口不断有回显或按键，超时一直被重置，超过 1 秒会误触发急停刹车。已改为基于 CLOCK_MONOTONIC 的定时心跳。
      2. 运行中按 0-9 调速不生效：已改为立刻按新档位更新速度（按 0 立即停）。
      3. 退出前未刷空串口：restoreAndStop() 增加 tcdrain(ser) 确保 "s\n" 发出后再关口，并补齐 SIGINT/SIGTERM/SIGHUP 处理避免终端卡死在 raw 模式。

  ──────
  三、利用你手头设备，最快把小车跑起来的步骤

  │ 先用现成工具，15 分钟内让轮子转起来：

  第 1 步：编译烧录 ESP32（现在就能做，不接轮子、不接 12V）

  你电脑已有 brew 和 cc，还没装 PlatformIO，终端直接跑：

    brew install platformio
    cd /Users/xlisp/CppPro/esp32car
    pio run -t upload
    cc -O2 -o carctl tools/carctl.c

  第 2 步：用示波器验证 ESP32 输出（零风险）

  1. 示波器地夹接 ESP32 GND，探头接 D25（左轮 PWM）。
  2. 跑 ./carctl /dev/cu.usbserial-1420，按 w（它会每 400ms 自动发心跳维持输出）。
  3. 示波器应看到 25kHz、3.3Vpp、占空比约 50% 的方波；按 2/8 看占空比跟着变，按 s 归零。
  4. 再分别点一下 D27（按 w 变 3.3V，按 s 变 0V）和 D26（按 w/x 高低电平翻转）。确认无误后按 q 退出。

  第 3 步：单轮 12V 体检（先不接 ESP32）

  1. 处理 1.5mm 胶壳线束（剪头剥皮或接转接线），把两根黑线 KEY1/KEY2（轮子微动开关）剪齐包电工胶布悬空，蓝线 FG 也先悬空不接。
  2. 12V 电源断电，核对三遍极性：黄 = +12V，绿 = GND，只接一个轮子。
  3. 上 12V 电，用万用表直流电压档测 蓝(FG)、灰(PWM)、白(FR)、棕(BREAK) 对 绿(GND) 的空载电压（并用手拨动轮子看蓝线电压峰值）：
      • 如果灰/白/棕都是 0V 或 ≤3.3V → 直接安全接 ESP32；
      • 如果某根脚空载就是 5V → 先告诉我测出来几伏，我们再加分压/限流电阻。


  第 4 步：架空单轮 → 双轮转起来

  1. 12V 断电，接好 4 根线（左轮先试）：
      • 共地：12V 电源负极(绿线) ↔ ESP32 GND（最关键，不共地不转或乱转）
      • ESP32 D25 → 灰 PWM（有 1kΩ 电阻就串上）
      • ESP32 D26 → 白 FR（有 1kΩ 电阻就串上）
      • ESP32 D27 → 棕 BREAK（有 10kΩ 电阻就从棕线并到 GND；台面临时试没有电阻也能先测，但复位瞬间可能轻抽一下）
  2. 把轮子架空或压牢防滚跑，打开 12V 电源。
  3. 运行 ./carctl /dev/cu.usbserial-1420，先按 2（20% 低速）再按 w 试转，按 s 停。
      • 若轮子不转或逻辑反了，把万用表测的电平告诉我，或按 src/main.cpp:37-38 调整 BRK_ACTIVE_LOW / PWM_INVERTED。
  4. 单轮没问题后，断电接上右轮（D32/D33/D21）。两轮镜像装在车两侧时一定有一边是反的，把 src/main.cpp:32-33 里反向那侧的 LEFT_REVERSED 或 RIGHT_REVERSED 改成 true 重烧即可。

  第 5 步：没买万向轮怎么最快下地跑？

  万向轮只是第三个支撑点，完全不用等它到货：

  • 找块硬纸板/木板/亚克力把两个轮子对称固定（用扎带或螺丝），
  • 车头底部贴一个光滑的东西当滑橇（Skid），比如：矿泉水瓶盖（光面朝下）、半个乒乓球、乐高光滑弧面砖、或者光滑塑料勺背，在木地板/瓷砖上就能顺畅两轮差速前进、后退、原地掉头！
  • 拖着长一点的 USB-C 线 + 12V 电源线就能先在地上跑起来（注意线别卷进轮子）。

  你现在可以先跑第 1~3 步，测完万用表那几根信号线的空载电压（以及 12V 电源标称电流是多少 A），如果有异常直接发给我我帮你调！
```

