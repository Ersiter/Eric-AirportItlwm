# FIX31 后普通 Wi-Fi 稳定性审查（2026-11-30）

基线 `ff82f3e5647ce3885f5d48417b6356a6a23d2163`，本轮开发基点
`dfda51fa8cab93db3b8056af4717970fdc6fd7fd`，独立分支
`fix/wifi-stability-after-fix31`。本记录不把本地构建或 mock 结果等同实机稳定性。

## 本轮修复

### 失效信道提示回退后，WCL 缓存仍用失效提示过滤

`641913ce` 在 `programWCLScan` 中允许原始请求的信道全部失效时回退到当前
有效信道，并将有效集合及 restriction 交给 HAL。但 `postWCLScanResult` 仍用
`deferredScan.channels/channelCount` 判断是否缓存 BSS。于是固件确实扫到的 BSS
虽可即时 post，却不进入本次缓冲区，结束时 `finalBSS` 为零。这是请求映射与
完成发布不一致的可达路径；FIX31 没有新增的“失效提示回退”分支。

修复将缓存判断改用 `ic_wcl_scan_channels{,6GHz}` 和
`ic_wcl_scan_restricted`，与本次下发 HAL 的有效请求一致。有效受限请求仍过滤
范围外的 BSS；未开始、替换中和已结束的请求不接纳结果。此处位于 WCL 共用层，
IWN/IWM/IWX 不需各自复制修复。

### MLD standing client 活跃时前台扫描错误使用无活动链路预算

`iwx_umac_scan_v17_fill_general` 原来仅把 Infrastructure 的 `bgscan` 当作
有活动链路的条件。`e45f463b` 引入默认 P2P client、`10584ce3` 保留 client 跨
Infrastructure 转换后，前台扫描可发生于 `bgscan=0 && sc_listener_up=1`。
`iwx_awdl_listen_abort` 仅关闭当前保护窗口，保留实际 client MAC/link/PHY 和
固件关联，所以零 `max_out_of_time/suspend_time` 不再符合实际资源状态。

修复将 MLD 活跃 standing link 计入扫描预算条件，使用已有有界时间策略；
仍按 active/passive 请求设置 FORCE_PASSIVE、SSID 位图和探测模板。没有新建
重试、扩大超时或停用功能。FIX31 的普通前台扫描没有这条常驻 client 路径。

Linux MLD `scan.c` 的 `iwl_mld_scan_iterator` 将所有非 P2P Device 的活动接口
计入 `active_vif`，再由 `iwl_mld_get_scan_type` 选择扫描预算。这是本次判断的
完整入口链路依据，而不只是字段相同：
https://codebrowser.dev/linux/linux/drivers/net/wireless/intel/iwlwifi/mld/scan.c.html
（2026-11-30 查阅的 2024–2025 Intel MLD 实现，未当作本机固件实测。）

## 两种空扫描的现场边界

原始 ZIP 均在 Tahoe `outputs/Distribution/Log Collect Command/`：

- `EricWirelessDiagnostics-25G229-20261130-120351-ms777E.zip`：
  `before.txt:65–66` 中，较早被动受限请求 n14 发布 16 BSS，主动请求 n32
  的 15 个信道发布 0 BSS、收到 ch149 beacon 258 次。
  `publishWCLBeacon` 的 beacon 计数早于最终请求信道过滤；该计数不能说明
  ch149 属于请求集合。原始请求集合未保留，不能把这笔样本直接认定为本次
  缓存修复的现场复现。
- `EricWirelessDiagnostics-25G229-20261130-120905-DHyer6.zip`：
  `before.txt:65–66,187` 是空 active/passive 扫描且 standing client 活跃。
  `kernel-before.txt:18,84,195,351,421` 多笔 `rx_mgmt=0`；因此这部分异常发生在
  WCL BSS 发布之前，缓存修复单独无法恢复未收到的帧。活动链路扫描预算修正
  覆盖该资源组合，但尚未实机验证它是否足以恢复这笔现场的扫频和收帧。

## 两次 driver unavailable 的实际来源

12:09 包 `live.txt:10466,22664` 明确是 `powerState[0] isUserPowerOff[1]`，
随后在 `10606,22779` 上报 `0xe0821804`；`14006,25939` 又收到电源开启请求。
源码调用链是 `AirportItlwm::setPOWER -> disableAdapter/enableAdapterWhenPowered
-> ItlIwx::disable/enable -> iwx_activate -> iwx_init_task`。
该包 `after.txt` 的 `recovery-request source=iwx_activate` 与此顺序吻合。
`handleWCLEvent` 对任何 DRIVER_STOPPED 均使用该 unavailable reason，系统统一
写入 watchdog analytics，不表示此次有固件 assert。该电源切换路径在 FIX31
也存在。本轮不修改正常电源切换，不能把它当成已证实的自动恢复循环。

## 连接后数据面的审查边界

11:36 包的 PEAP 成功和 DHCP ACK 已确认；11:34:37.788、11:35:12.789
CoreWiFi 报 tcp friction 并触发 broken-backhaul auto-join，随后才记录对应
非自愿断链。收发 counters 在共用 net80211/STA TX 层更新，AWDL 数据有独立
入口；completion 共享回收边界的 ce6bd452 回归已经被 b18f25dd 修正，当前
`advance <= queued`。本轮没有重新修改 EAPOL/WPA 或 AWDL 专用 completion。

已查看普通 STA 的队列满/OACTIVE、发送统计入口、接收解密后统计入口以及
WCL 的流量快照。现有抓包只覆盖 EAPOL/DHCP，缺少触发 tcp friction 的业务
TCP 流与逐包固件 ACK 对照，尚未确认该 P1 问题由真实通信故障或错误统计
引起。两处 P0 修复不作为 P1 已解决的证据。

## 独立反证复核与验证

- 缓存修复不改变硬件信道权限，只统一 HAL 请求和结果接纳；正常受限扫描、
  6 GHz 独立位图、pending/deferred/restart 边界检查通过。
- timing 修改只作用于 MLD standing link 活跃且原本不算 bgscan 的分支。
  非 MLD、无 standing 的前台扫描及普通后台扫描维持原策略；CDB 第二个
  LMAC 的命令填充保持现有能力条件。
- 主机测试直接抽取源码中的 general 参数生成函数和 currentScan 表达式，
  使用最小固件上下文 mock。覆盖 active/passive × CDB × foreground/background
  × standing，共 16 个命令组合，另测非 MLD 隔离和缓存接纳边界。
  HEAD 旧代码分别在 standing 预算、失效提示缓存用例失败；修改后通过。
  这不模拟真实固件调度或空口收发。
- Xcode 26.4 / macOS SDK 26.4 / Tahoe Debug x86_64 构建通过。
- 实机扫描恢复、802.1X 连续性和 broken-backhaul 行为：未验证。

主机脚本及构建日志位于 Tahoe
`work/wireless/wifi/stability-scan-20261130/`，不进入驱动分发包。
