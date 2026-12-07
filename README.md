# Sample_Project_RA6M3_ISP_Boot_loader_I2C_app

[繁體中文](README.md) | [English](README.en.md)

EK-RA6M3 的 I2C ISP App 範例，使用配對的 A3V1 映像與既有 ISP 封包。

- MCU／EVB：R7FA6M3AH3CFC／EK-RA6M3 v1。
- IDE／SDK：e² studio、FSP 6.7.0、LLVM Embedded Toolchain for Arm 22.1.0。
- 預設連線：100 kHz，7-bit Slave `0x20`。PC 透過 MCU Host Bridge 與裝置通訊。
- Log：獨立 SCI7。1 ms GPT0 中斷計數與舉旗標，`loop()` 處理 LED／Log。

## 建置與操作

1. 在 e² studio 匯入此工程，確認 FSP 6.7.0，執行 **Project → Build Project**。
2. 初次安裝使用版載 J-Link／SWD 下載配對 Boot 的 ELF／HEX。
3. 開啟 Tool，執行 **Open + Probe Host**，再選 **I2C ISP → Discover Target**。
4. 已在 App 時，執行一次 **Enter Boot**，再確認 live 狀態為 Boot。
5. 載入配對 App 的 `Debug/Sample_Project_RA6M3_ISP_Boot_loader_I2C_app_update.bin`，確認識別與連線條件，再執行 **Start Device Update**。
6. 以 END／EOT、APP_READY 與完整 256-byte installed metadata 確認結果。

App 由配對 Boot 啟動。App 的 HEX／BIN 僅涵蓋 App 區域，Boot 使用自己的 programmer 映像。

## 完整指南

[Markdown](docs/PROJECT_GUIDE.md) · [離線 HTML](docs/PROJECT_GUIDE.html) · [PDF](docs/PROJECT_GUIDE.pdf)

- [接線與供電](docs/PROJECT_GUIDE.html#接線與供電)
- [Boot mode 與版載 J-Link](docs/PROJECT_GUIDE.html#Boot-mode-與版載-J-Link)
- [機制與原始碼](docs/PROJECT_GUIDE.html#機制與原始碼)

配對工程：`Sample_Project_RA6M3_ISP_Boot_loader_I2C`、`Sample_Project_RA6M3_ISP_Boot_loader_I2C_app`。獨立傳輸工程：`Sample_Project_RA6M3_I2C_Slave_Transfer`。

J16 保持開路以執行使用者 Flash。J10 DEBUG USB 提供版載 J-Link／SWD 燒錄。
SCI7 Log 使用 J23 上的獨立 3.3 V 相容 USB-UART，與除錯連線分開。

## UART terminal 與 ALIVE

- SCI7 Log 使用 115200 baud、8-N-1，與 ISP 資料介面分開。
- MCU Log TX：P613／J23-2。MCU Log RX：P614／J23-1。USB-UART 與 EVB 共地，使用 3.3 V 相容訊號。
- Terminal 傳送 `Z`、`z`、`X` 或 `x` 會要求一般 MCU 軟體重置，不必按 Enter。
- 按鍵由前景 `UARTx_Process()` 處理。ISP 串流、未完成的封包或回覆仍占用資料介面時，重置延後至閒置。
- 重置訊息完成傳送後才重置。此操作不發送 Tool Enter Boot，也不設定 ENTER cookie。
- 每筆 ALIVE 使用獨立的 `uint32_t g_u32_counter` 加 1，顯示 `count=1, 2, 3...`。開機時初始化為 0。
- `get_tick()` 保留給 1 ms 計時與 timeout。Boot 不提供 terminal 按鍵功能。

## 封包 trace

- Custom Transfer 與 App 沿用 RL78／RH850 的 framed RX／TX 格式，包含 sequence、command、length 與完整 payload。
- Payload 使用大寫十六進位，每行 8 bytes，以 CRLF 換行。最後不足 8 bytes 的資料也以 CRLF 完整換行，空 payload 顯示 `data=[]`。
- 格式化由前景透過完整 `tiny_printf()` 處理。中斷 callback 僅排入資料。
- 4 筆有界佇列讓資料協定在 Log 輸出跟不上時仍可繼續處理。佇列滿時顯示 `TRACE ISP LOG_DROP=0xNNNN`。
- I2C TX 於實體回覆完成後才列印。放棄的回覆不列為已送達。
- 每秒 ALIVE 等待封包 trace 結束後再輸出，期間保留 timer 事件。
- Xmodem 的 framed command 沿用 UART trace 標籤。CRC128 串流持續服務，不逐一列印所有 raw block。
- `src/isp_project_config.h` 的 `RA6M3_LOG_ENABLE` 控制診斷 trace 與週期 Log。Boot 不加入封包 trace。

## 角色與啟動流程

- 角色：App。
- [RA6M3／I2C Boot／App 流程與平台差異](https://released.github.io/slide_boot_loader_for_RA6/architecture.html#boot-flow-ra6m3-i2c)。
- Transfer 使用自己的 programmer HEX，不進入 Flash 更新路徑。
- Boot 與 App 維持配對的映像及 IRQ 契約。
- [實板驗證範圍、耗時與結果限制](https://released.github.io/slide_boot_loader_for_RA6/experiments.html#ra6m3-i2c-update-measurements).

## 實板驗證

- EK-RA6M3 v1 / R7FA6M3AH3CFC：IIC2、100 kHz、7-bit 位址 `0x20`。
- 獨立 Transfer 通過三次 PING/ECHO/counter 測試與三次 final live INFO 確認，不擦寫 Flash。
- 配對 Boot/App 通過 23,044-byte 正式 App 與 64 / 128 / 256 / 512 / 1024 / 1952 KiB 測試映像，皆確認 END CRC、APP_READY 與完整 256-byte installed metadata。
- Host counter assessment 保留 UNAVAILABLE。診斷 `LOG_DROP` 代表有界文字輸出遺失，不能據此認定 I2C 二進位封包遺失。
- [量測、來源識別與結果限制](https://released.github.io/slide_boot_loader_for_RA6/experiments.html#ra6m3-i2c-update-measurements)。
