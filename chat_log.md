
```
> 帮我看看这个电路和设计等做了有什么问题，修正一下？ 另外我的esp32已经买了，图片我也拍了 esp32_done.png 。你看看怎么最快跑起来？ 12v电源，我家里有usb
  ttl，示波器，万用表。你看看怎么最快跑起来这个小车。这个轮子也买了两个，万向轮还没买。

○ Thought for 2m 30s (The connected ESP32 is already recognized by macOS through its built-in serial interface, confirming that the drivers and USB cable are fully functional. External U...)
● Ran (ls -la /Users/xlisp/CppPro/esp32car && find /Users/xlisp/CppPro/esp32car -maxdepth 3 -not -path '*/.*')
● Explored 6 files (README.md, platformio.ini, main.cpp, +3)
… 6 more actions (2 searches, 4 commands: 1 failed) …
● Edited 4 files (platformio.ini, main.cpp, carctl.c, +1)
● Ran 2 commands (+1 · git status -s && git diff --stat) (ctrl+o to expand)

▸ Thought for 27s, 1.0k tokens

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
  • FG（蓝线）与信号线 5V 烧口风险：ESP32 GPIO 只耐 3.3V，不耐 5V。这类扫地机轮子有些 FG 是 5V 推挽输出，或者控制脚内部上拉到 5V。首次测试先不要接蓝线 FG；上 12V
  后先用万用表测各信号脚对地电压：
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
      4. 增加极性适配开关：顶部新增 BRK_ACTIVE_LOW 和 PWM_INVERTED（因为不同批次扫地机轮子偶有反向 PWM 或高电平刹车，实测若不对改一行即可）；并优化上电顺序（先锁存刹车电平再设
      OUTPUT，消除上电毛刺）。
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

────────────────────────────────────────────────────────────
> platformio 已经安装好了，配件 10kΩ 电阻 ×2    棕(BREAK)线接 GND 下拉，保证 ESP32 复位期间电机保持刹车
  1kΩ 电阻 ×4~6（强烈建议）    信号线串联限流保护，防止轮子内部上拉 5V 倒灌伤 ESP32 IO
  1.5mm 8P 转接线 / 接线端子    注意：轮子胶壳 A1501-H08 是 1.5mm 细间距，2.54mm 杜邦线插不进去！ 可剪线剥皮接接线端子，或买 1.5mm ZH/A1501 8P 配套座子
  470-1000µF 电解电容（耐压≥25V，建议接上）    并联在 12V 电源端，吸收急刹反电动势回馈与启动压降 。还有面包板都买好了。=》usb插入了esp32了。开刷吧！

○ Thought for 14.8s (Tool paths verified and build environment initialized. Initial compilation triggers toolchain downloads requiring extended timeout windows. Compiling control utility...)
● Ran 2 commands (+1 · cd /Users/xlisp/CppPro/esp32car && cc -O2 -Wall -Wextra -o carctl tools/carctl.c && pio run -t upload --upload-port /dev/cu.usbserial-1420) (ctrl+o to expand)

  已检测到 ESP32 串口 /dev/cu.usbserial-1420 和 PlatformIO 6.2.0，已经开始编译 carctl 并通过 PlatformIO 下载 espressif32 工具链、编译并烧录固件（首次下载工具链通常需要 1~3
  分钟），完成后我立刻汇报并帮你验证串口通信！

○ Thought for 1m 8s (Platform manifest unconditionally mandates multiple massive toolchain and framework packages without optional flags. Triggers massive multi-gigabyte downloads during...)
● Checked 1 task (task-39)
● Explored 1 file (task-39.log)
… 8 more actions (1 read, 5 commands, 2 tasks) …
● Edited 1 file (platformio.ini)
● Ran (cd /Users/xlisp/CppPro/esp32car && pio run -t upload --upload-port /dev/cu.usbserial-1420) (ctrl+o to expand)

  刚才默认的 espressif32@9.0.0 会强行下载一个近 1GB 且经典 ESP32 用不到的 RISC-V 工具链（预计耗时 2 小时），我已把 platformio.ini 固定为经典精简版 espressif32@6.9.0
  并重新开始编译烧录，进度很快就会回来。

● Checked 1 task (task-66)
● Explored 1 file (task-66.log) (ctrl+o to expand)

▸ Thought for 10s, 394 tokens

  espressif32@6.9.0 已经在顺利下载 toolchain-xtensa-esp32 了（目前 10%，约 12 分钟，后面还有 framework-arduinoespressif32，全程不走代理大概 20
  分钟；如果你本机开着代理想几十秒下完，直接把代理地址如 http://127.0.0.1:7890 发我，我立刻切过去加速）。

  不急的话就让它后台下着，下完会自动编译并烧录到 /dev/cu.usbserial-1420。趁这会儿你可以先把面包板和电源部分接好（先别插 ESP32 到 12V 共地，等烧完测完波形再接）：

  趁下载时间先把硬件准备好

  1. 面包板电源轨（12V 断电状态下接）：
      • 把 470–1000µF 电解电容（耐压≥25V） 并联在 12V 电源正负极上。
      • ⚠ 电解电容有极性：有白条/短脚的一侧是 负极（–） 接 12V 负极（绿线），长脚是 正极（+） 接 12V 正极（黄线），千万别接反！
  2. 先做单轮空载 12V 体检（完全不接 ESP32）：
      • 用 1.5mm 8P 转接线或端子，只接 一个轮子 的 黄(+12V) 和 绿(GND)（两根黑线 KEY1/KEY2 和蓝线 FG 先绝缘悬空）。
      • 给 12V 上电，用万用表直流电压档（黑表笔接绿线 GND），分别量 灰(PWM)、白(FR)、棕(BREAK)、蓝(FG) 的空载电压（测蓝线时顺手慢转一下轮子看最高电压），把 4
      个电压值发给我，我帮你确认是否全在 3.3V 安全范围内。
  3. 面包板信号保护电路（先插好电阻等 ESP32）：
      • 左轮：D25 ──[1kΩ]── 灰，D26 ──[1kΩ]── 白，D27 ──┬── 棕（┬ 再接 [10kΩ] 到 GND）
      • 右轮：D32 ──[1kΩ]── 灰，D33 ──[1kΩ]── 白，D21 ──┬── 棕（┬ 再接 [10kΩ] 到 GND）
      • 共地线留好：12V 负极（绿线） ↔ ESP32 GND。


  烧录完成我会自动收到通知并立刻告诉你！

────────────────────────────────────────────────────────────
> 你能生成好看的接线图吗？文本这种图很难看。完整的教程的接线图，123 怎么做，图文并茂。

○ Thought for 4m 59s (Generated diagrams meet publication standards across all wiring overviews, breadboard details, and bring-up steps. Proceeding to structure these visual assets into...)
● Ran 1 command, checked 1 task (which rsvg-convert inkscape magick convert qlmanage sips python3 2>&1; ls "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" 2>&1; python3 -c...)
● Edited 1 file (render_diagrams.py)
… 9 more actions (5 reads, 2 edits, 2 commands) …
● Checked 1 task (task-66)
● Edited 1 file (README.md) (ctrl+o to expand)

  已经帮你生成了 3 张高清（Retina 2×）工程级接线与实战流程图，并整理成了一份完整的图文教程（全部逐张核对过，无文字遮挡、引脚完全对应你的 esp32_done.png 实物板）：

  📖 图文完整教程与高清大图

  • 完整图文教程：docs/TUTORIAL.md（已同步在 README.md 顶部添加入口）
  • 图 1 — 完整接线总图（台面测试版）：docs/01_wiring_overview.png
      • 精确标出你这块 30-pin ESP32 的每个丝印脚（D25/D26/D27、D32/D33/D21、GND）、双轮 8 线色彩、1kΩ 串联保护、10kΩ 下拉、电容极性与必接共地。
  • 图 2 — 面包板实物插法 & 元器件防接反识别：docs/02_breadboard_detail.png
      • 精确到面包板孔位的插法示意 + 电解电容“长正短负/白条指负”大图 + 1kΩ / 10kΩ 色环对照 + A1501-H08 1.5mm 胶壳 1~8 脚线序。
  • 图 3 — 1 → 2 → 3 → 4 分步上电调试流程：docs/03_bringup_steps.png
      • 从示波器验 25kHz 方波 → 万用表单轮体检 → 架空单轮试转 → 双轮校准 + 瓶盖滑橇下地跑，附带底部键盘操控速查条。


  你可以在终端直接一键打开三张大图查看：

    open docs/01_wiring_overview.png docs/02_breadboard_detail.png docs/03_bringup_steps.png
  ──────
  ⏳ 后台刷机进度

  espressif32@6.9.0 的 toolchain-xtensa-esp32 已下到 62%（剩余约 6 分钟，之后再下 framework-arduinoespressif32 并自动编译烧录到 /dev/cu.usbserial-1420）。等它烧完我立刻通知你！

────────────────────────────────────────────────────────────
> 下好了吗？ 给我路径，我下载拷贝进去。

○ Thought for 39.7s (Target platform version sits outside the initial truncated search results due to release ordering. Terminating the stalled synchronization process eliminates databas...)
● Ran 1 command, checked 1 task (ls -la ~/.platformio/packages/ && ls -lh ~/.platformio/.cache/downloads/ · task-66)
● Explored 1 file (task-66.log)
● Ran 3 commands, killed 1 task (ls -la ~/.platformio/platforms/ && cat ~/.platformio/platforms/espressif32@6.9.0/platform.json | head -n 90 · tail -n +91 ~/.platfor...) (ctrl+o to expand)

▸ Thought for 24s, 462 tokens

  toolchain-xtensa-esp32（96 MB）已经下完装好了！刚才卡在 14% 断流的是最后一个大包 framework-arduinoespressif32（234.9 MB），我已把卡住的下载停掉了。

  只需要手动下载这 1 个文件

  剩下 tool-esptoolpy 只有 0.5 MB，pio 几秒就能自己下完。

  • 下载链接（234.9 MB）：
    https://dl.registry.platformio.org/download/platformio/tool/framework-arduinoespressif32/3.20017.241212+sha.dcc1105b/framework-arduinoespressif32-3.20017.241212+sha.dcc1105b.tar.gz


  下载完怎么放进去（二选一）

  • 方式 A（最省事，推荐）：直接下载到默认 ~/Downloads/，下好喊我一声（或你自己跑下面这行命令），我直接帮你安装并开刷：
    pio pkg install -g --tool "file:///Users/xlisp/Downloads/framework-arduinoespressif32-3.20017.241212+sha.dcc1105b.tar.gz"

  • 方式 B（手动解压拷贝）：解压后把内容放到这个目录（注意目录里面直接是 package.json、cores/、tools/，别多套一层文件夹）：
    /Users/xlisp/.platformio/packages/framework-arduinoespressif32/


  下好告诉我路径，我马上给你编译刷进 ESP32 并验证串口！

Resume with -c (or command below):
agy --conversation=a7b1f711-f48f-437b-ae49-918bcc6079a5


────────────────────────────────────────────────────────────
> 403: 没法下载。我在服务器上面快。root@yellow-bytes-7:~# wget
  https://dl.registry.platformio.org/download/platformio/tool/framework-arduinoespressif32/3.20017.241212+sha.dcc1105b/framework-arduinoespressif32-3.20017.241212+sha.dcc1105b.tar.gz
  --2026-12-08 12:27:59--
  https://dl.registry.platformio.org/download/platformio/tool/framework-arduinoespressif32/3.20017.241212+sha.dcc1105b/framework-arduinoespressif32-3.20017.241212+sha.dcc1105b.tar.gz
  Resolving dl.registry.platformio.org (dl.registry.platformio.org)... 88.198.170.159
  Connecting to dl.registry.platformio.org (dl.registry.platformio.org)|88.198.170.159|:443... connected.
  HTTP request sent, awaiting response... 403 Forbidden
  2026-12-08 12:27:59 ERROR 403: Forbidden.

  root@yellow-bytes-7:~#

○ Thought for 43.1s (Registry server rejects direct script downloads with 403 Forbidden because it restricts traffic exclusively to proprietary clients. Direct retrieval from the officia...)
● Ran (curl -sI "https://dl.registry.platformio.org/download/platformio/tool/framework-arduinoespressif32/3.20017.0/framework-arduinoespressif32-3.20017.0.tar.gz" | head -n 5 ; echo "---...)
● Explored 1 file (arduino.py) (ctrl+o to expand)

  PlatformIO 自己的 CDN 对直接 wget 限制了 403，改用 Espressif 官方 GitHub Release（同一个完整包，里面自带 tools/platformio-build.py 和 package.json，已测 HTTP 200 可直下）：

  在你的服务器 yellow-bytes-7 上跑：

    wget https://github.com/espressif/arduino-esp32/releases/download/2.0.17/esp32-2.0.17.zip

  （约 243 MB）

  下完 scp 传到 Mac（比如 ~/Downloads/esp32-2.0.17.zip），传好跟我说一声，我直接帮你解压放到 /Users/xlisp/.platformio/packages/framework-arduinoespressif32/、补齐版本号并立刻编译刷进你的
  ESP32！

───────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────
>
───────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────

Resume with -c (or command below):
agy --conversation=a7b1f711-f48f-437b-ae49-918bcc6079a5

~/CppPro/esp32car master 49m 18s
❯ agy --conversation=a7b1f711-f48f-437b-ae49-918bcc6079a5 --dangerously-skip-permissions


      ▄▀▀▄        Antigravity CLI 1.5.25
     ▀▀▀▀▀▀       aalizzwell58@gmail.com
    ▀▀▀▀▀▀▀▀      Gemini 4 Neon (High)
   ▄▀▀    ▀▀▄     ~/CppPro/esp32car
  ▄▀▀      ▀▀▄

────────────────────────────────────────────────────────────
> 帮我看看这个电路和设计等做了有什么问题，修正一下？ 另外我的esp32已经买了，图片我也拍了 esp32_done.png 。你看看怎么最快跑起来？ 12v电源，我家里有usb
  ttl，示波器，万用表。你看看怎么最快跑起来这个小车。这个轮子也买了两个，万向轮还没买。

○ Thought for 2m 30s (The connected ESP32 is already recognized by macOS through its built-in serial interface, confirming that the drivers and USB cable are fully functional. External U...)
● Ran (ls -la /Users/xlisp/CppPro/esp32car && find /Users/xlisp/CppPro/esp32car -maxdepth 3 -not -path '*/.*')
● Explored 6 files (README.md, platformio.ini, main.cpp, +3)
… 6 more actions (2 searches, 4 commands: 1 failed) …
● Edited 4 files (platformio.ini, main.cpp, carctl.c, +1)
● Ran 2 commands (+1 · git status -s && git diff --stat) (ctrl+o to expand)

▸ Thought for 27s, 1.0k tokens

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
  • FG（蓝线）与信号线 5V 烧口风险：ESP32 GPIO 只耐 3.3V，不耐 5V。这类扫地机轮子有些 FG 是 5V 推挽输出，或者控制脚内部上拉到 5V。首次测试先不要接蓝线 FG；上 12V
  后先用万用表测各信号脚对地电压：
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
      4. 增加极性适配开关：顶部新增 BRK_ACTIVE_LOW 和 PWM_INVERTED（因为不同批次扫地机轮子偶有反向 PWM 或高电平刹车，实测若不对改一行即可）；并优化上电顺序（先锁存刹车电平再设
      OUTPUT，消除上电毛刺）。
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

────────────────────────────────────────────────────────────
> platformio 已经安装好了，配件 10kΩ 电阻 ×2    棕(BREAK)线接 GND 下拉，保证 ESP32 复位期间电机保持刹车
  1kΩ 电阻 ×4~6（强烈建议）    信号线串联限流保护，防止轮子内部上拉 5V 倒灌伤 ESP32 IO
  1.5mm 8P 转接线 / 接线端子    注意：轮子胶壳 A1501-H08 是 1.5mm 细间距，2.54mm 杜邦线插不进去！ 可剪线剥皮接接线端子，或买 1.5mm ZH/A1501 8P 配套座子
  470-1000µF 电解电容（耐压≥25V，建议接上）    并联在 12V 电源端，吸收急刹反电动势回馈与启动压降 。还有面包板都买好了。=》usb插入了esp32了。开刷吧！

○ Thought for 14.8s (Tool paths verified and build environment initialized. Initial compilation triggers toolchain downloads requiring extended timeout windows. Compiling control utility...)
● Ran 2 commands (+1 · cd /Users/xlisp/CppPro/esp32car && cc -O2 -Wall -Wextra -o carctl tools/carctl.c && pio run -t upload --upload-port /dev/cu.usbserial-1420) (ctrl+o to expand)

  已检测到 ESP32 串口 /dev/cu.usbserial-1420 和 PlatformIO 6.2.0，已经开始编译 carctl 并通过 PlatformIO 下载 espressif32 工具链、编译并烧录固件（首次下载工具链通常需要 1~3
  分钟），完成后我立刻汇报并帮你验证串口通信！

○ Thought for 1m 8s (Platform manifest unconditionally mandates multiple massive toolchain and framework packages without optional flags. Triggers massive multi-gigabyte downloads during...)
● Checked 1 task (task-39)
● Explored 1 file (task-39.log)
… 8 more actions (1 read, 5 commands, 2 tasks) …
● Edited 1 file (platformio.ini)
● Ran (cd /Users/xlisp/CppPro/esp32car && pio run -t upload --upload-port /dev/cu.usbserial-1420) (ctrl+o to expand)

  刚才默认的 espressif32@9.0.0 会强行下载一个近 1GB 且经典 ESP32 用不到的 RISC-V 工具链（预计耗时 2 小时），我已把 platformio.ini 固定为经典精简版 espressif32@6.9.0
  并重新开始编译烧录，进度很快就会回来。

● Checked 1 task (task-66)
● Explored 1 file (task-66.log) (ctrl+o to expand)

▸ Thought for 10s, 394 tokens

  espressif32@6.9.0 已经在顺利下载 toolchain-xtensa-esp32 了（目前 10%，约 12 分钟，后面还有 framework-arduinoespressif32，全程不走代理大概 20
  分钟；如果你本机开着代理想几十秒下完，直接把代理地址如 http://127.0.0.1:7890 发我，我立刻切过去加速）。

  不急的话就让它后台下着，下完会自动编译并烧录到 /dev/cu.usbserial-1420。趁这会儿你可以先把面包板和电源部分接好（先别插 ESP32 到 12V 共地，等烧完测完波形再接）：

  趁下载时间先把硬件准备好

  1. 面包板电源轨（12V 断电状态下接）：
      • 把 470–1000µF 电解电容（耐压≥25V） 并联在 12V 电源正负极上。
      • ⚠ 电解电容有极性：有白条/短脚的一侧是 负极（–） 接 12V 负极（绿线），长脚是 正极（+） 接 12V 正极（黄线），千万别接反！
  2. 先做单轮空载 12V 体检（完全不接 ESP32）：
      • 用 1.5mm 8P 转接线或端子，只接 一个轮子 的 黄(+12V) 和 绿(GND)（两根黑线 KEY1/KEY2 和蓝线 FG 先绝缘悬空）。
      • 给 12V 上电，用万用表直流电压档（黑表笔接绿线 GND），分别量 灰(PWM)、白(FR)、棕(BREAK)、蓝(FG) 的空载电压（测蓝线时顺手慢转一下轮子看最高电压），把 4
      个电压值发给我，我帮你确认是否全在 3.3V 安全范围内。
  3. 面包板信号保护电路（先插好电阻等 ESP32）：
      • 左轮：D25 ──[1kΩ]── 灰，D26 ──[1kΩ]── 白，D27 ──┬── 棕（┬ 再接 [10kΩ] 到 GND）
      • 右轮：D32 ──[1kΩ]── 灰，D33 ──[1kΩ]── 白，D21 ──┬── 棕（┬ 再接 [10kΩ] 到 GND）
      • 共地线留好：12V 负极（绿线） ↔ ESP32 GND。


  烧录完成我会自动收到通知并立刻告诉你！

────────────────────────────────────────────────────────────
> 你能生成好看的接线图吗？文本这种图很难看。完整的教程的接线图，123 怎么做，图文并茂。

○ Thought for 4m 59s (Generated diagrams meet publication standards across all wiring overviews, breadboard details, and bring-up steps. Proceeding to structure these visual assets into...)
● Ran 1 command, checked 1 task (which rsvg-convert inkscape magick convert qlmanage sips python3 2>&1; ls "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" 2>&1; python3 -c...)
● Edited 1 file (render_diagrams.py)
… 9 more actions (5 reads, 2 edits, 2 commands) …
● Checked 1 task (task-66)
● Edited 1 file (README.md) (ctrl+o to expand)

  已经帮你生成了 3 张高清（Retina 2×）工程级接线与实战流程图，并整理成了一份完整的图文教程（全部逐张核对过，无文字遮挡、引脚完全对应你的 esp32_done.png 实物板）：

  📖 图文完整教程与高清大图

  • 完整图文教程：docs/TUTORIAL.md（已同步在 README.md 顶部添加入口）
  • 图 1 — 完整接线总图（台面测试版）：docs/01_wiring_overview.png
      • 精确标出你这块 30-pin ESP32 的每个丝印脚（D25/D26/D27、D32/D33/D21、GND）、双轮 8 线色彩、1kΩ 串联保护、10kΩ 下拉、电容极性与必接共地。
  • 图 2 — 面包板实物插法 & 元器件防接反识别：docs/02_breadboard_detail.png
      • 精确到面包板孔位的插法示意 + 电解电容“长正短负/白条指负”大图 + 1kΩ / 10kΩ 色环对照 + A1501-H08 1.5mm 胶壳 1~8 脚线序。
  • 图 3 — 1 → 2 → 3 → 4 分步上电调试流程：docs/03_bringup_steps.png
      • 从示波器验 25kHz 方波 → 万用表单轮体检 → 架空单轮试转 → 双轮校准 + 瓶盖滑橇下地跑，附带底部键盘操控速查条。


  你可以在终端直接一键打开三张大图查看：

    open docs/01_wiring_overview.png docs/02_breadboard_detail.png docs/03_bringup_steps.png
  ──────
  ⏳ 后台刷机进度

  espressif32@6.9.0 的 toolchain-xtensa-esp32 已下到 62%（剩余约 6 分钟，之后再下 framework-arduinoespressif32 并自动编译烧录到 /dev/cu.usbserial-1420）。等它烧完我立刻通知你！

────────────────────────────────────────────────────────────
> 下好了吗？ 给我路径，我下载拷贝进去。

○ Thought for 39.7s (Target platform version sits outside the initial truncated search results due to release ordering. Terminating the stalled synchronization process eliminates databas...)
● Ran 1 command, checked 1 task (ls -la ~/.platformio/packages/ && ls -lh ~/.platformio/.cache/downloads/ · task-66)
● Explored 1 file (task-66.log)
● Ran 3 commands, killed 1 task (ls -la ~/.platformio/platforms/ && cat ~/.platformio/platforms/espressif32@6.9.0/platform.json | head -n 90 · tail -n +91 ~/.platfor...) (ctrl+o to expand)

▸ Thought for 24s, 462 tokens

  toolchain-xtensa-esp32（96 MB）已经下完装好了！刚才卡在 14% 断流的是最后一个大包 framework-arduinoespressif32（234.9 MB），我已把卡住的下载停掉了。

  只需要手动下载这 1 个文件

  剩下 tool-esptoolpy 只有 0.5 MB，pio 几秒就能自己下完。

  • 下载链接（234.9 MB）：
    https://dl.registry.platformio.org/download/platformio/tool/framework-arduinoespressif32/3.20017.241212+sha.dcc1105b/framework-arduinoespressif32-3.20017.241212+sha.dcc1105b.tar.gz


  下载完怎么放进去（二选一）

  • 方式 A（最省事，推荐）：直接下载到默认 ~/Downloads/，下好喊我一声（或你自己跑下面这行命令），我直接帮你安装并开刷：
    pio pkg install -g --tool "file:///Users/xlisp/Downloads/framework-arduinoespressif32-3.20017.241212+sha.dcc1105b.tar.gz"

  • 方式 B（手动解压拷贝）：解压后把内容放到这个目录（注意目录里面直接是 package.json、cores/、tools/，别多套一层文件夹）：
    /Users/xlisp/.platformio/packages/framework-arduinoespressif32/


  下好告诉我路径，我马上给你编译刷进 ESP32 并验证串口！

────────────────────────────────────────────────────────────
> 403: 没法下载。我在服务器上面快。root@yellow-bytes-7:~# wget
  https://dl.registry.platformio.org/download/platformio/tool/framework-arduinoespressif32/3.20017.241212+sha.dcc1105b/framework-arduinoespressif32-3.20017.241212+sha.dcc1105b.tar.gz
  --2026-12-08 12:27:59--
  https://dl.registry.platformio.org/download/platformio/tool/framework-arduinoespressif32/3.20017.241212+sha.dcc1105b/framework-arduinoespressif32-3.20017.241212+sha.dcc1105b.tar.gz
  Resolving dl.registry.platformio.org (dl.registry.platformio.org)... 88.198.170.159
  Connecting to dl.registry.platformio.org (dl.registry.platformio.org)|88.198.170.159|:443... connected.
  HTTP request sent, awaiting response... 403 Forbidden
  2026-12-08 12:27:59 ERROR 403: Forbidden.

  root@yellow-bytes-7:~#

○ Thought for 43.1s (Registry server rejects direct script downloads with 403 Forbidden because it restricts traffic exclusively to proprietary clients. Direct retrieval from the officia...)
● Ran (curl -sI "https://dl.registry.platformio.org/download/platformio/tool/framework-arduinoespressif32/3.20017.0/framework-arduinoespressif32-3.20017.0.tar.gz" | head -n 5 ; echo "---...)
● Explored 1 file (arduino.py) (ctrl+o to expand)

  PlatformIO 自己的 CDN 对直接 wget 限制了 403，改用 Espressif 官方 GitHub Release（同一个完整包，里面自带 tools/platformio-build.py 和 package.json，已测 HTTP 200 可直下）：

  在你的服务器 yellow-bytes-7 上跑：

    wget https://github.com/espressif/arduino-esp32/releases/download/2.0.17/esp32-2.0.17.zip

  （约 243 MB）

  下完 scp 传到 Mac（比如 ~/Downloads/esp32-2.0.17.zip），传好跟我说一声，我直接帮你解压放到 /Users/xlisp/.platformio/packages/framework-arduinoespressif32/、补齐版本号并立刻编译刷进你的
  ESP32！

────────────────────────────────────────────────────────────
> /Users/xlisp/Downloads/esp32-2.0.17.zip 下载好了。

○ Thought for 1m 49s (Initial inspection of `package.json` reveals a version mismatch where standard semantic versioning conflicts with the framework's internal wrapper expectations. Adj...)
● Ran 5 commands, killed 1 task (ls -lh /Users/xlisp/Downloads/esp32-2.0.17.zip && unzip -l /Users/xlisp/Downloads/esp32-2.0.17.zip | head -n 30 && ls -la /dev/cu.*...) (ctrl+o to expand)

  已解压注册好 framework-arduinoespressif32，PlatformIO 直接识别跳过下载了！正在装最后 0.5 MB 的 tool-esptoolpy、编译并刷入 /dev/cu.usbserial-1420，几十秒就好。

● Checked 1 task (task-135) (ctrl+o to expand)

  tool-esptoolpy 已装好，正在编译固件并即将烧录到 /dev/cu.usbserial-1420（最后几秒）。

○ Thought for 49.5s (Flash successful on ESP32 revision v3.1 at increased baud rate with verified data hash. Executing live serial smoke test via boot banner read and command query respo...)
● Ran (cd /Users/xlisp/CppPro/esp32car && ls -lh carctl && python3 -c " import os, termios, time, select fd = os.open('/dev/cu.usbserial-1420', os.O_RDWR | os.O_NOCT...) (ctrl+o to expand)

  🎉 烧录成功，而且串口实测已通！

  烧录 & 通信验证结果

  • 芯片：ESP32-D0WD-V3 (revision v3.1)，460800 波特率一次性校验通过（RAM 6.8%，Flash 23.4%），以后改代码重烧只需 5 秒！
  • 串口自检实测（/dev/cu.usbserial-1420）：
      • 发送 ? → 正常返回 [st] L:+0 R:+0 fgL:0Hz fgR:0Hz
      • 发送 s → 正常返回 ok
  • 上位机控制程序：carctl 也已经编好了。
  ──────
  现在立刻开始 Step 1（对照 docs/03_bringup_steps.png）

  1. 先别接 12V 和轮子，终端直接跑：
    cd /Users/xlisp/CppPro/esp32car
    ./carctl /dev/cu.usbserial-1420

  2. 示波器验波形：
      • 地夹子夹 ESP32 的 GND；
      • 探头点 D25，在终端按 w → 应该看到 25.0 kHz、3.3Vpp、占空比 ~50% 的方波（按 2 / 8 看占空比跟着变，按 s 归零）；
      • 再点 D27（按 w 变 3.3V，按 s 变 0V）和 D26（按 w/x 翻转高低电平）。
  3. 示波器确认正常后，就按 docs/TUTORIAL.md 的 Step 2 单轮上 12V 用万用表量一下 灰/白/棕/蓝 四根线对绿线的空载电压，测完发我，咱们直接上电开转！

```
