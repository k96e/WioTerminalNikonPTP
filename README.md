# WioNikonRemote

Wio Terminal（SAMD51）通过 Type-C 口以 **USB Host** 方式连接尼康微单（Z 系列），用 **PTP** 协议实现：

- 拍照（释放快门，可选“先对焦再拍”），照片存到相机存储卡，拍完在屏幕上显示相机返回的缩略图
- 读取拍摄参数：快门、光圈、ISO（含自动 ISO 标识）、曝光补偿、白平衡、对焦模式、测光、释放模式、曝光模式、电量、剩余张数
- 设定拍摄参数：可选值列表直接从相机读取（PTP `DevicePropDesc` 的枚举/范围），不硬编码，换镜头或换模式后列表会自动刷新
- 事件同步：轮询尼康 `GetEvent`，在机身上转拨盘时，屏幕上的数值会实时跟着变
- 深色卡片式界面，五向键 + 3 个按键操作

![home](WioNikonRemote/docs/02_home.png) ![picker](WioNikonRemote/docs/03_picker_iso.png)
![preview](WioNikonRemote/docs/09_preview.png) ![waiting](WioNikonRemote/docs/01_waiting.png)

> 截图由 `WioNikonRemote/extras/host_sim` 主机仿真渲染，布局、字体和文字基准点的规则与设备上的 Seeed_Arduino_LCD 一致。

---

## 1. 硬件连接

```
Wio Terminal Type-C ──(USB OTG 转接头/线)── 相机 USB 口
```

- 相机端：设置菜单里把 USB 连接模式设为 **MTP/PTP**；如果机身有“USB 供电”选项，建议关掉。
- **按要求，本固件不拉低 `PIN_USB_HOST_ENABLE`，也不操作 `OUTPUT_CTR_5V`**，只调用 `USBHost::Init()` 切换到 Host 模式（`config.h` 和 `WioNikonRemote.ino` 里都有注释说明）。也就是说 Wio Terminal 不会主动向 Type-C 口输出 5 V。相机一般要检测到 VBUS 才会进入 USB 模式，这部分由你的硬件提供（例如带供电的 OTG Y 线或带电源的 Hub）。
- 调试日志：Type-C 口被 Host 占用，所以日志走 40Pin 排针上的 **Serial1**（pin 8 = TXD，pin 10 = RXD，115200 8N1），接 USB 转串口模块查看，做法与 Seeed Wiki 键盘示例相同。

## 2. 直接刷入固件（UF2）

不想自己编译的话，可以直接用 [`release/WioNikonRemote.uf2`](release/WioNikonRemote.uf2)：

1. 用 USB 线把 Wio Terminal 接到电脑，**快速拨两下电源开关**（往下拨到底再松开，连续两次），蓝色 LED 呼吸闪烁，电脑上出现名为 `Arduino` 的 U 盘。
2. 把 `WioNikonRemote.uf2` 拖进这个 U 盘，复制完成后板子自动重启运行新固件。

该 UF2 用 Seeeduino SAMD 1.8.6 + USB Stack=Arduino 编译，烧写地址 `0x4000`（跳过 16 KB Bootloader），family ID `0x55114460`（SAMD51）。

## 3. 开发环境

| 项目 | 设置 |
|---|---|
| 板卡包 URL | `https://files.seeedstudio.com/arduino/package_seeeduino_boards_index.json` |
| 板卡 | Seeeduino Wio Terminal（`Seeeduino:samd:seeed_wio_terminal`，已用 1.8.6 编译通过） |
| Tools ▸ USB Stack | **Arduino**（不要选 TinyUSB，否则会和 USB Host 驱动冲突） |
| 依赖库 | [USB_Host_Library_SAMD](https://github.com/gdsports/USB_Host_Library_SAMD)（gdsports），装到 Arduino 的 `libraries` 目录 |
| LCD 库 | Seeed_Arduino_LCD（板卡包自带，无需安装） |
| JPEG 解码 | TJpgDec（ChaN），源码已放在工程内（`tjpgd.c/.h`），无需另装 |

> ⚠ Seeed 板卡包里自带一个同样提供 `Usb.h` 的旧版 `USBHost` 库，它单次传输最多只能收 255 字节。必须安装上面这个 gdsports 版本，Arduino 会优先用 sketchbook 里的库。编译日志里应看到 `Using library USB Host Library SAMD ... Arduino/libraries/USB_Host_Library_SAMD`。如果错用了旧库，编译会直接报错（`inTransfer` 的参数类型不同），不会悄悄生成一个不能用的固件。

命令行编译示例：

```bash
arduino-cli core install Seeeduino:samd --additional-urls https://files.seeedstudio.com/arduino/package_seeeduino_boards_index.json
```

```bash
git clone https://github.com/gdsports/USB_Host_Library_SAMD ~/Arduino/libraries/USB_Host_Library_SAMD
```

```bash
arduino-cli compile --fqbn Seeeduino:samd:seeed_wio_terminal WioNikonRemote
```

### 上传

固件运行后 Type-C 口工作在 Host 模式，电脑识别不到串口。重新上传前要**快速拨两下电源开关**进入 Bootloader（蓝色 LED 呼吸闪烁），然后再上传（Seeed Wiki 中的说明）。

## 4. 操作

| 按键 | 主界面 | 参数选择器 |
|---|---|---|
| 五向 ◀ ▶ | 在 8 个参数卡片间移动 | 选上一个 / 下一个值（按住加速） |
| 五向 ▲ ▼ | 在上下两行之间切换 | 同 ▶ / ◀ |
| 五向按下 | 打开该参数的选择器 | 写入相机（Apply） |
| A（右） | **拍照** | 关闭选择器并拍照 |
| B（中） | 切换“拍前自动对焦”（AF ON/OFF） | — |
| C（左） | 相机信息页 | 取消 |

- 顶栏：连接状态点、曝光模式徽标（P/S/A/M，跟随机身拨盘）、机型、剩余张数、电量。
- 卡片右上角的小锁表示相机报告该参数只读（例如当前模式下不可调，或由机身拨杆决定）。
- 底栏：状态提示（设置中、对焦中、曝光中、保存中、错误原因），以及与实体按键顺序对应的提示（C · B · A）。
- 拍照流程：`Focusing… → Exposing…`（屏幕闪一下）`→ Saving… → Preview`。缩略图显示 4 秒，按任意键提前返回，按 A 直接再拍一张。

## 5. 实现的 PTP 指令

| 代码 | 名称 | 用途 |
|---|---|---|
| 0x1002 / 0x1003 | OpenSession / CloseSession | 会话（OpenSession 的事务 ID 为 0） |
| 0x1001 | GetDeviceInfo | 厂商、机型、固件版本、支持的操作和属性 |
| 0x90CA | Nikon GetVendorPropCodes | 尼康私有属性（如 0xD100 快门、0xD1F1 剩余张数） |
| 0x1014 | GetDevicePropDesc | 读取当前值、可写标志、可选值（枚举/范围） |
| 0x1016 | SetDevicePropValue | 设置参数（相机回 Busy 时自动重试） |
| 0x90C7 | Nikon GetEvent | 属性变化、新文件、拍摄完成等事件 |
| 0x90C2 | Nikon ChangeCameraMode(1/0) | 进入 / 退出 PC 控制模式。默认只在机身不进入该模式就拒绝拍摄时才使用，拍完立即退出（见 `config.h` 的 `APP_PC_CONTROL_MODE`） |
| 0x9207 | Nikon InitiateCaptureRecInMedia | 拍照并存卡；参数 0xFFFFFFFE 表示先 AF，0xFFFFFFFF 表示不 AF |
| 0x100E | InitiateCapture | 不支持 0x9207 的机型用它兜底 |
| 0x90C8 | Nikon DeviceReady | 等待曝光、写卡完成 |
| 0x1008 / 0x100A | GetObjectInfo / GetThumb | 区分新建的文件夹与照片，取缩略图 |
| 0x1004 / 0x1005 | GetStorageIDs / GetStorageInfo | 剩余张数兜底 |
| USB 类请求 0x66 | Device Reset + CLEAR_FEATURE(HALT) | 通信出错时恢复并重开会话 |

属性：0x5001 电量、0x5005 白平衡、0x5007 光圈、0x500A 对焦、0x500B 测光、0x500D/0xD100 快门、0x500E 曝光模式、0x500F ISO、0x5010 曝光补偿、0x5013 释放模式、0xD16A 自动 ISO、0xD1F1 剩余张数。操作码和属性码已与 libgphoto2 的 `ptp.h` 核对。

## 6. 代码结构

```
release/             预编译的 UF2 固件
WioNikonRemote/      Arduino 工程目录（文件夹名必须与 .ino 同名）
  WioNikonRemote.ino   界面状态机：等待 / 主界面 / 选择器 / 信息页 / 预览；按键与拍摄流程
  ptp_transport.*      USBDeviceConfig 驱动：枚举 PTP 接口（类 6/1/1），容器收发，
                       短包与零长度包处理、Device Reset 恢复
  usb_bulk.*           SAMD51 批量管道（直接操作寄存器，单缓冲区，硬件自动重试 NAK）
  nikon_camera.*       会话、DeviceInfo/PropDesc 解析、参数读写、事件、拍摄、数值格式化
  ui.*                 320x240 界面（每块区域先画到 Sprite 再整块推送，不闪烁）
  jpeg_view.*          缩略图解码；160x120 的缩略图放大 2 倍铺满全屏
  input.*              按键消抖与长按连发
  ptp_codes.h          PTP / 尼康代码
  config.h             可调选项（默认 AF、预览时长、事件轮询间隔、日志开关）
  extras/host_sim/     主机仿真测试（Arduino 编译时会忽略这个目录）
```

几处关键的实现细节：
- SAMD51 Host 的 DMA 每次按整包（64 字节）写入，所以批量 IN 每次的读取长度都是 64 的整数倍（最多 512 字节），缓冲区按 4 字节对齐，不会写越界。
- 数据阶段长度正好是 64 的整数倍时，相机会再发一个零长度包；读响应时会跳过它。
- 相机还没准备好时会 NAK，由 USB 控制器每帧自动重试，直到驱动自己设的超时时间。
- 批量收发**不走** USB_Host_Library_SAMD 的 `inTransfer`/`outTransfer`，库只负责枚举和控制传输。库在每次传输时都会重新分配管道，并且设成双缓冲区（`PCFG.BK = 1`），但只配置了缓冲区 0，缓冲区 1 的地址为 0、包长 8 字节。一次 IN 传输有多个包时，控制器会紧接着把下一个包收进缓冲区 1，这个包就丢了。表现是只有一个包的应答（如 OpenSession）正常，第一次多包数据（GetDeviceInfo）永远收不全，一直超时。另外库是按一个不会自动清除的状态位来数 NAK 的，相机停顿十几毫秒就会放弃并重发请求。现在 `usb_bulk.cpp` 参照 TinyUSB 的 `hcd_samd.c`，每次枚举时把管道配置一次（单缓冲区），之后一次收发一个包，数据切换位由硬件保持。
- 每次 IN 最多只读剩余数据量（向上取整到 64 字节），这样即使相机在数据正好对齐时不发零长度包，响应容器也不会被并进数据阶段。

## 7. 主机仿真测试

真机之外，`extras/host_sim` 会在 PC 上编译**原样的固件代码**（含 `.ino`），连接一台模拟的 Z 6_2。模拟相机按真实 USB 语义工作：64 字节分包、短包结束传输、64 的整数倍后跟零长度包、队列为空时 NAK、事务 ID 校验，还可以设置成在数据包之间停顿，或者在数据正好对齐时不发零长度包。LCD 也是模拟的，测试过程中会输出截图。

```bash
WioNikonRemote/extras/host_sim/build.sh
```

覆盖的场景包括：未连接 / 连接 / 断开；全部参数的解析与格式化；用选择器设置 ISO（含相机回 Busy 后重试）；长按连发；机身拨盘改值后事件刷新；只读参数；信息页；AF 与非 AF 拍摄、跳过新建文件夹取缩略图、剩余张数刷新；101 种 DeviceInfo 长度；18 种缩略图长度（正好落在 64/512 字节边界及其 ±1）；相机在数据包之间停顿 30 ms、对齐时不发零长度包，以及两者同时出现的情况；只有在 PC 控制模式下才能拍摄的机身（进入后拍完会退出）、对焦失败、拍摄后没有新图像事件、Z 系列的先临时对象后正式文件（正式文件 0.5 秒或 3 秒后才到）。当前结果为 **ALL PASSED**。测试还会确认固件没有写 `PIN_USB_HOST_ENABLE` 和 `OUTPUT_CTR_5V`。

> 仿真只能证明协议逻辑和界面正确，不能替代真机。SAMD51 USB 硬件的时序、具体机型的固件行为，仍需在实物上验证，可以对照 Serial1 日志排查。

## 8. 已知限制

- Wio Terminal 是 USB **全速**（12 Mbit/s）Host，所以只拉取缩略图，不下载原图，也不做实时取景。
- 设备上的界面文字为英文：TFT_eSPI 自带的 GFX 字体只含 ASCII。如需中文，要另外生成点阵字库。
- 曝光模式一般由机身拨盘决定，所以以徽标显示。相机若报告它可写，`setParam(P_MODE, …)` 接口已经支持。
- **PC 控制模式**：尼康机身进入这个模式后，会全屏显示“已连接到计算机”，机身按键和屏幕都被锁定，只能由主机控制。默认固件先不进入这个模式直接拍；只有机身拒绝拍摄时才进入，拍完马上切回普通模式。如果要像 libgphoto2 那样一直保持在 PC 模式，把 `APP_PC_CONTROL_MODE` 设为 1。
- 尼康 Z 系列拍摄后会先报告一个临时对象（句柄最高位不同，此时还没有缩略图），约 0.5 秒后才报告卡上的正式文件和拍摄完成事件。固件收到第一张图像后会继续等到拍摄完成（最多 `APP_IMAGE_SETTLE_MS`），以最后报告的图像为准；取缩略图时如果相机回复“没有缩略图 / 忙”，会在 `APP_THUMB_WAIT_MS` 内重试。
- 拍摄后如果相机报告对焦失败，界面显示 “Focus failed”；如果 15 秒内（`APP_IMAGE_EVENT_MS`）没有收到新图像事件，显示 “No new image”，不会再误报 “Saved”。
- 白平衡、释放模式等少数取值的名称按 libgphoto2 的表翻译；表里没有的值显示为十六进制（如 `0x801A`），不影响设置。

## 9. 参考资料

- Seeed Wiki：[Wio Terminal USB Host 概述](https://wiki.seeedstudio.com/Wio-Terminal-USBH-Overview/)、[USB Host 键盘示例](https://wiki.seeedstudio.com/Wio-Terminal-USBH-Keyboard/)（库依赖、Serial1 调试方式、Bootloader 上传方法）
- [gdsports/USB_Host_Library_SAMD](https://github.com/gdsports/USB_Host_Library_SAMD)（`Usb.cpp` 中的 `InTransfer/OutTransfer/dispatchPkt` 语义）
- Seeed ArduinoCore-samd `cores/arduino/USB/samd21_host.c`（`UHD_Init` 与 VBUS 状态）
- [libgphoto2 camlibs/ptp2](https://github.com/gphoto/libgphoto2/tree/master/camlibs/ptp2)：`ptp.h`（尼康操作码/属性码）、`library.c`（尼康拍摄流程）、`config.c`（取值含义）
- PIMA 15740 / ISO 15740（PTP）与 USB Still Image Capture Device Class 规范
