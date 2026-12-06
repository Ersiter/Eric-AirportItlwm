# Text of the project site, one block per language. build.py uses these blocks for README and docs/web/<path>/index.html.
# Markup inside a string: [text](key) is a link (key from URLS, or #anchor), `x` is code, **x** is bold.
# To add a language: copy the "en-US" block, translate it, and add one entry to LANGS.

BASE = 'https://ersiter.github.io/Eric-AirportItlwm/web/'

URLS = {
    'itlwm': 'https://github.com/OpenIntelWireless/itlwm',
    'zxystd': 'https://github.com/zxystd',
    'oiw': 'https://github.com/OpenIntelWireless',
    'laobamac': 'https://github.com/laobamac/itlwm',
    'openbsd': 'https://github.com/openbsd/src',
    'bearssl': 'https://bearssl.org/',
    'linux': 'https://github.com/torvalds/linux/tree/master/drivers/net/wireless/intel/iwlwifi',
    'hostap': 'https://w1.fi/',
    'forbidden': 'https://github.com/retropineaple/ForbiddenItlwm',
    'simplebcm': 'https://github.com/laobamac/SimpleBCM/tree/fcec84c2afb00d28ff85d33e241afd826dfb5ae0',
    'apple_eap8021x': 'https://github.com/apple-oss-distributions/eap8021x/tree/89340102f408cbac3d6703fb56e0c5ee8755b01f',
    'goldengate': 'https://github.com/Ersiter/Eric-AirportItlwm/blob/main/AirportItlwm/WCL/GoldenGate.md',
    'crazyhulk': 'https://github.com/crazyhulk',
    'owl': 'https://github.com/seemoo-lab/owl',
    'acidanthera': 'https://github.com/acidanthera',
    'bpr': 'https://github.com/acidanthera/BrcmPatchRAM',
    'blackcat': 'https://github.com/AppleIntelWiFi/Black80211-Catalina',
    'black80211': 'https://github.com/rpeshkov/black80211',
    'voodoo': 'https://github.com/mercurysquad/Voodoo80211',
    'repo': 'https://github.com/Ersiter/Eric-AirportItlwm',
    'fix31': 'https://github.com/Ersiter/Eric-AirportItlwm/releases/tag/FIX31-20261109',
    'latest': 'https://github.com/Ersiter/Eric-AirportItlwm/releases/latest',
    'releases': 'https://github.com/Ersiter/Eric-AirportItlwm/releases',
    'bt_releases': 'https://github.com/Ersiter/Eric-BlueToolFixup/releases',
    'issues': 'https://github.com/Ersiter/Eric-AirportItlwm/issues',
    'newissue': 'https://github.com/Ersiter/Eric-AirportItlwm/issues/new',
    'plist': 'https://github.com/Ersiter/Eric-AirportItlwm/blob/main/AirportItlwm/WCL/Info.plist',
    'enterprise': 'https://github.com/Ersiter/Eric-AirportItlwm/blob/main/docs/WPA3-Enterprise.md',
    'be200md': 'https://github.com/Ersiter/Eric-AirportItlwm/blob/main/docs/BE200.md',
    'license': 'https://github.com/Ersiter/Eric-AirportItlwm/blob/main/LICENSE',
    'fwlicense': 'https://github.com/Ersiter/Eric-AirportItlwm/blob/main/iwlwifi-firmware-license',
}

# code shown in the menu, folder under docs/ ('' = site root), native name, value for <html lang>
LANGS = [
    ('en-US', '', 'English', 'en'),
    ('zh-Hans', 'zh-hans', '简体中文', 'zh-Hans'),
    ('zh-Hant', 'zh-hant', '繁體中文', 'zh-Hant'),
    ('de', 'de', 'Deutsch', 'de'),
    ('fr', 'fr', 'Français', 'fr'),
    ('ru', 'ru', 'Русский', 'ru'),
]

S = {}

S['en-US'] = dict(
    title='Eric-AirportItlwm: native macOS Wi-Fi for Intel cards, 802.11n to Wi-Fi 7',
    skip='Skip to content', menu='Menu', nav_aria='Sections',
    nav=['What works', 'Cards', 'Install', 'Continuity', 'Report', 'Build', 'Lineage', 'License'],
    eyebrow='Open source · GPL-2.0 · x86_64',
    h1='Native macOS Wi-Fi for Intel cards, from 802.11n to Wi-Fi 7',
    sub='macOS 14 Sonoma to 27 Golden Gate · WPA3 · 6 GHz · 802.11be · BE200 / BE201 and every card itlwm supports',
    lead='Eric-AirportItlwm connects Intel Wi-Fi cards through the native macOS Wi-Fi interface. It extends itlwm with Wi-Fi 7, 6 GHz, WPA3-Personal and WPA3-Enterprise, and experimental AirDrop and Instant Hotspot support. Firmware is included in the kext.',
    cta=['Download from Releases', 'View on GitHub', 'Issues'],
    star='If it works for you, a ⭐ on [GitHub](repo) helps other Intel users find it.',
    credit='Built on [itlwm](itlwm) and [laobamac/itlwm](laobamac). See [lineage and credits](#lineage).',
    stats=['link rate', 'transmit', 'receive', 'on hardware'],
    note='Measured on a BE200 with a TP-Link Archer BE550 Pro and this project’s [Fix31 build](fix31): macOS 26.7.3, 6 GHz, 320 MHz, two streams.',
    lin_h2='Lineage and credits',
    lin_big="This project exists only because of other people's source code. It keeps all of itlwm and AirportItlwm and adds to it; it does not replace them. Thank you to everyone below.",
    chain=['[zxystd](zxystd) / [OpenIntelWireless](itlwm)',
     'The native Tahoe/Sequoia Apple wireless interface',
     'This tree'],
    lin_flow='**itlwm** by [zxystd](zxystd) / [OpenIntelWireless](itlwm) → [laobamac/itlwm](laobamac) (the native Tahoe/Sequoia Apple wireless interface) → this tree, which keeps all of it and adds the Wi-Fi 7 transport and MLD firmware path, WPA3 SAE/H2E and OWE, 6 GHz, 320 MHz and multi-link, following Linux `iwlwifi` (`mld`, `mvm`) and `mac80211` command by command.',
    cred_h3='Credits',
    cred=['[zxystd](zxystd) and [OpenIntelWireless](oiw): itlwm, AirportItlwm for macOS 14 Sonoma, and the iwn/iwm/iwx HALs',
     '[laobamac](laobamac): the native IO80211 / Skywalk / WCL interface for Tahoe and Sequoia, and its '
     'review and direction',
     '[OpenBSD](openbsd), Stefan Sperling and contributors: net80211 (including FreeBSD-origin portions), iwn, iwm, iwx and the SAE '
     'implementation',
     '[BearSSL](bearssl), Thomas Pornin: P-256 arithmetic for SAE',
     '[Linux iwlwifi and mac80211](linux): the behavioural reference for every firmware command',
     '[hostap / wpa_supplicant](hostap): SAE, RSNXE and handshake behaviour',
     '[retropineaple/ForbiddenItlwm](forbidden): AWDL on Intel cards; the AX listener and the AWDL table '
     'check follow it',
     '[crazyhulk](crazyhulk): AWDL interface groundwork and the BlueToolFixup BLE patches',
     '[SimpleBCM](simplebcm) contributors and Apple: Golden Gate 802.1X component inputs, [Apple EAP8021X](apple_eap8021x) source, and the Apple-signed awdl_d2d bundle from Tahoe 26.7.3.',
     '[seemoo-lab/owl](owl): open AWDL implementation used as a protocol reference',
     '[Acidanthera](acidanthera): MacKernelSDK, Lilu, BrcmPatchRAM / BlueToolFixup',
     'Mieze, for macOS receive-path guidance',
     'The projects itlwm credits: [Black80211-Catalina](blackcat), [black80211](black80211), '
     '[Voodoo80211](voodoo), usr-sse2 and others',
     "Intel, for the firmware, distributed under [Intel's firmware license](fwlicense)",
     'Everyone who sent routers, hardware and logs'],
    works_h2='What works',
    th_works=['Feature', 'Cards', 'Status'],
    ok='Works', dev='In development',
    cards_all='all', cards_ac='AC and newer', cards_axbe='AX and BE', cards_ax210='AX210/AX211/AX411, BE', cards_be='BE',
    cards_awdl='iwn (PAN), iwm, AX, BE',
    works=[
     ('WPA2-Personal, WPA2-Enterprise (PEAP), WPA2/WPA3 transition networks', 'all', 'ok', ''),
     ('WPA3-Enterprise 128-bit / Suite-B-192',
      'all',
      'dev',
      'requires adapter/firmware cipher support; hardware authentication and Apple PMK delivery pending'),
     ('WPA3-Personal (SAE, H2E), Enhanced Open (OWE)', 'all', 'ok', 'on BE200'),
     ('802.11ac (VHT), 160 MHz', 'ac', 'ok', ''),
     ('802.11ax (HE)', 'axbe', 'ok', ''),
     ('6 GHz', 'ax210', 'ok', 'on BE200'),
     ('802.11be (EHT), 320 MHz', 'be', 'ok', 'BE200 hardware result'),
     ('Multi-link (MLO / eMLSR)',
      'be',
      'dev',
      'firmware link selection and eMLSR implemented; hardware validation pending'),
     ('Sleep and wake, recovery from firmware errors', 'all', 'ok', ''),
     ('AirDrop / AWDL',
      'awdl',
      'dev',
      'native peer cache and bidirectional pre-pairing observed on BE200/macOS 26.7; AirDrop lists remain '
      'empty'),
     ('Instant Hotspot (iPhone in the Wi-Fi menu)', 'all', 'dev', '')],
    cards_h2='Supported cards',
    th_cards=['Generation', 'Cards', 'PCI device IDs (`8086:xxxx`)', 'HAL / firmware'],
    see_plist='see [Info.plist](plist)',
    cards_p='The firmware for every card is built into the kext. For the BE family the hardware revision picks the firmware and the highest adapted API is tried first. Wi-Fi 7 "SC" (BE211/BE213, `6E70` `D240` `D340` `E340` `E440` `9327`) now identifies SC FM/WH and SC2 WH and selects their c107 firmware; the package ships no c102/c103/c106 fallback assets, SC2 FM, c108/c109 (LINK v9) and on-hardware validation remain future work. SC and SC2 publish no PNVM. AX221 declares no EHT; BE213/Killer 1735x keeps EHT but no UHB320; BE211/1775 keep both.',
    install_h2='Install',
    steps=['Download the package for your macOS from [Releases](releases): `Tahoe-26.0-26.3` / '
     '`Tahoe-26.4-and-later` for macOS 26, `Sequoia-15.2-15.3` / `Sequoia-15.4-and-later` for macOS 15.2 or '
     'later, `Sonoma-14.0-14.3` / `Sonoma-14.4-and-later` for macOS 14, `GoldenGate-27` for macOS 27. **Release** for '
     'daily use; **Debug** keeps the diagnostic logs a report needs.',
     'Put the kext in `EFI/OC/Kexts/` and add it to `Kernel → Add`. Enable only one Intel Wi-Fi kext per '
     'boot. If one config boots both systems, limit each kext to its system: Tahoe 26.0–26.3.x '
     '(`25.0.0`–`25.3.99`), Tahoe 26.4–26.x (`25.4.0`–`25.99.99`), Sequoia 15.2–15.3.x '
     '(`24.2.0`–`24.3.99`), Sequoia 15.4–15.x (`24.4.0`–`24.99.99`), Sonoma 14.0–14.3 (`23.0.0`–`23.3.99`), '
     'Sonoma 14.4–14.x (`23.4.0`–`23.99.99`), Golden Gate `27.0.0`–`27.99.99`.',
     'Do not combine it with OpenCore Legacy Patcher\'s "Modern Wireless" root patches or any IO80211 / '
     "Skywalk replacement: this driver uses the system's own Wi-Fi stack.",
     'Keep a bootable copy of your EFI and test from a USB stick first.'],
    boot_h3='Boot arguments',
    th_boot=['Argument', 'Effect'],
    boot=['Enable experimental AWDL, including llw0, and the firmware path selected for the adapter. On MLD cards this includes '
     'the standing GO.',
     'Request the local two-letter country code. On compatible IWX/IWM firmware this uses Intel\'s OEM '
     'test-mode MCC request (firmware-enforced ~2-hour active window followed by a ~15-minute cooldown; '
     'omit for daily use and let LAR learn the country from nearby APs).',
     'Disable HE/EHT on WCL targets. Enabled by default when firmware supports it.',
     'Opt in to WPA2-Personal selection on eligible WPA2/WPA3 transition networks. Off by default; excludes '
     '6 GHz and MLO.',
     'Enable verbose driver logging. Debug builds already include verbose logs.'],
    cont_h2='Continuity',
    hot_h3='Instant Hotspot',
    hot_p='Instant Hotspot uses Bluetooth discovery and activation, directed Wi-Fi scanning and native authentication. A BE200 on macOS 26.7 has connected to an iPhone hotspot. Automatic discovery, reconnection and sustained reliability remain under validation.',
    awdl_h3='AirDrop (AWDL)',
    awdl_p="`awdl0` is created and macOS's own AWDL stack drives it. AirDrop needs the card to listen on AWDL's channel while staying on your network. Every Intel card except the AX411 has a single radio (Wi-Fi 7 eMLSR is single radio too), so the firmware time-shares the two:",
    awdl_li=['**AX cards** (pre-MLD firmware): a standing listener with its own channel context, the construction '
     '[ForbiddenItlwm](forbidden) runs on the AX211 with AirDrop working both ways.',
     '**BE cards** (MLD firmware) use a standing P2P GO with separate management, multicast and peer '
     'queues. Foreground scans release the GO context; off-channel background scans release it when '
     'required. Availability windows reserve home-channel time for infrastructure traffic. Operation '
     'without a Wi-Fi association and sustained AirDrop transfers await hardware validation.',
     '**iwm cards** (7000, 8000 and 9000 series): the standing listener starts after joining Wi-Fi. The '
     'expanded hardware coverage is experimental and awaits hardware results.',
     '**iwn cards with PAN and P2P** (6205 and 6235 first): join Wi-Fi on channel 6 and enable `-itlawdl`. '
     'The same-channel AirDrop path awaits hardware verification.'],
    awdl_p2='AirDrop requires working Bluetooth LE advertising and scanning. [Eric-BlueToolFixup](bt_releases) provides optional Intel BLE patches and is released separately. The AWDL path uses the native macOS peer cache and interface layout checks. Discovery, window scheduling and data transport are experimental.',
    rep_h2='Reporting a problem',
    rep_p='Use the Debug package. Run `Collect-EricWirelessDiagnostics.command` before reproducing. Open a [GitHub issue](issues) with your adapter, other device and the result. Send the ZIP privately if it contains network metadata.',
    rep_btn='Open an issue',
    build_h2='Build', copy='Copy', copied='Copied',
    build_p='Build with Xcode and the pinned MacKernelSDK. The Golden Gate target can embed the read-only 802.1X compatibility overlay for user-space components missing from macOS 27; see [GoldenGate.md](goldengate) for its pinned inputs and build command. [BE200.md](be200md) describes firmware selection, MLD links and AWDL coexistence. [WPA3-Enterprise.md](enterprise) covers authentication modes, cipher support, PMK delivery and hardware limits.',
    lic_h2='License',
    lic_p="GPL-2.0, as inherited from itlwm. Intel firmware is distributed under its own license: see [Intel's firmware license](fwlicense). Full text: [LICENSE](license).",
    foot=['Repository', 'Releases', 'Issues'],
)

S['zh-Hans'] = dict(
    title='Eric-AirportItlwm：Intel 无线网卡的 macOS 原生驱动，从 802.11n 到 Wi-Fi 7',
    skip='跳到正文', menu='菜单', nav_aria='目录',
    nav=['功能', '网卡', '安装', '接续互通', '反馈', '编译', '源流', '许可'],
    eyebrow='开源 · GPL-2.0 · x86_64',
    h1='Intel 无线网卡的 macOS 原生驱动，从 802.11n 到 Wi-Fi 7',
    sub='macOS 14 Sonoma 至 27 Golden Gate · WPA3 · 6 GHz · 802.11be · BE200 / BE201 以及 itlwm 支持的全部网卡',
    lead='Eric-AirportItlwm 通过 macOS 原生 Wi-Fi 界面连接 Intel 无线网卡，在 itlwm 基础上提供 Wi-Fi 7、6 GHz、WPA3 个人级和企业级认证，以及实验性的隔空投送和即时热点支持。固件随 kext 内置。',
    cta=['前往 Releases 下载', 'GitHub 仓库', 'Issues'],
    star='如果觉得好用，欢迎在 [GitHub](repo) 上点个 ⭐ Star，让更多用 Intel 网卡的人看到。',
    credit='基于 [itlwm](itlwm) 与 [laobamac/itlwm](laobamac)。见[源流与致谢](#lineage)。',
    stats=['链路速率', '发送', '接收', '实机'],
    note='BE200 使用 TP-Link Archer BE550 Pro 和本项目[Fix31版本](fix31)实测：macOS 26.7.3，6 GHz，320 MHz，双流。',
    lin_h2='源流与致谢',
    lin_big='本项目的存在完全依赖他人的源代码。它保留 itlwm 与 AirportItlwm 的全部内容并在其上增加功能，并非替代。感谢下列所有人。',
    chain=['[zxystd](zxystd) / [OpenIntelWireless](itlwm)', 'Tahoe/Sequoia 原生 Apple 无线接口', '本仓库'],
    lin_flow='[zxystd](zxystd) / [OpenIntelWireless](itlwm) 的 **itlwm** → [laobamac/itlwm](laobamac)（Tahoe/Sequoia 原生 Apple 无线接口）→ 本仓库：保留以上全部，并新增 Wi-Fi 7 传输层与 MLD 固件路径、WPA3 SAE/H2E 与 OWE、6 GHz、320 MHz 和多链路，按 Linux `iwlwifi`（`mld`、`mvm`）与 `mac80211` 逐条命令实现。',
    cred_h3='致谢',
    cred=['[zxystd](zxystd) 与 [OpenIntelWireless](oiw)：itlwm、macOS 14 Sonoma 的 AirportItlwm，以及 iwn/iwm/iwx HAL',
     '[laobamac](laobamac)：Tahoe 与 Sequoia 的原生 IO80211 / Skywalk / WCL 接口，以及审阅与指导',
     '[OpenBSD](openbsd)、Stefan Sperling 与贡献者：net80211（含源自 FreeBSD 的部分）、iwn、iwm、iwx 与 SAE 实现',
     '[BearSSL](bearssl)，Thomas Pornin：SAE 所用的 P-256 运算',
     '[Linux iwlwifi 与 mac80211](linux)：每条固件命令的行为参照',
     '[hostap / wpa_supplicant](hostap)：SAE、RSNXE 与握手行为参照',
     '[retropineaple/ForbiddenItlwm](forbidden)：Intel 网卡上的 AWDL；AX 监听器与 AWDL 接口表检查参照它',
     '[crazyhulk](crazyhulk)：AWDL 接口的前期工作和 BlueToolFixup 的 BLE 补丁',
     '[SimpleBCM](simplebcm) 贡献者与 Apple：Golden Gate 802.1X 组件输入、[Apple EAP8021X](apple_eap8021x) 源码，以及 Tahoe 26.7.3 附带的 Apple 签名 awdl_d2d.bundle。',
     '[seemoo-lab/owl](owl)：开源 AWDL 实现，用作协议参照',
     '[Acidanthera](acidanthera)：MacKernelSDK、Lilu、BrcmPatchRAM / BlueToolFixup',
     'Mieze：macOS 接收路径方面的指导',
     'itlwm 原有致谢的项目：[Black80211-Catalina](blackcat)、[black80211](black80211)、[Voodoo80211](voodoo)、usr-sse2 '
     '等',
     'Intel：固件，按 [Intel 固件许可](fwlicense)分发',
     '所有提供路由器、硬件和日志的测试者'],
    works_h2='功能',
    th_works=['功能', '网卡', '状态'],
    ok='可用', dev='开发中',
    cards_all='全部', cards_ac='AC 及以上', cards_axbe='AX、BE', cards_ax210='AX210/AX211/AX411、BE', cards_be='BE',
    cards_awdl='iwn（PAN）、iwm、AX、BE',
    works=[
     ('WPA2 个人级、WPA2 企业级（PEAP）、WPA2/WPA3 过渡网络', 'all', 'ok', ''),
     ('WPA3-Enterprise 128-bit / Suite-B-192', 'all', 'dev', '依网卡与固件密码套件能力开放，实机认证及 Apple PMK 下发待验证'),
     ('WPA3 个人级（SAE、H2E）、增强型开放网络（OWE）', 'all', 'ok', 'BE200 实机'),
     ('802.11ac（VHT）、160 MHz', 'ac', 'ok', ''),
     ('802.11ax（HE）', 'axbe', 'ok', ''),
     ('6 GHz', 'ax210', 'ok', 'BE200 实机'),
     ('802.11be (EHT), 320 MHz', 'be', 'ok', 'BE200 实机'),
     ('Multi-link (MLO / eMLSR)', 'be', 'dev', '已实现固件链路选择与 eMLSR，实机验证待完成'),
     ('睡眠唤醒、固件出错自动恢复', 'all', 'ok', ''),
     ('隔空投送 / AWDL', 'awdl', 'dev', 'BE200/macOS 26.7 已观测到原生对端缓存与双向预配对，AirDrop 列表仍为空'),
     ('即时热点（在 Wi-Fi 菜单里直接连 iPhone）', 'all', 'dev', '')],
    cards_h2='支持的网卡',
    th_cards=['代际', '型号', 'PCI 设备 ID（`8086:xxxx`）', '驱动层 / 固件'],
    see_plist='见 [Info.plist](plist)',
    cards_p='所有网卡的固件都已内置。BE 系列按硬件版本选择固件，先试最高的已适配 API。Wi-Fi 7 的「SC」代（BE211/BE213，`6E70` `D240` `D340` `E340` `E440` `9327`）现已支持 SC FM/WH 与 SC2 WH 的识别及 c107 固件选择；随包没有 c102/c103/c106 回退资产，SC2 FM、c108/c109（LINK v9）与实机验证仍待后续。SC/SC2 没有公开 PNVM。AX221 不宣告 EHT；BE213/Killer 1735x 保留 EHT 但不宣告 UHB320；BE211/1775 保持两者。',
    install_h2='安装',
    steps=['在 [Releases](releases) 下载对应系统的包：macOS 26 用 `Tahoe-26.0-26.3` / `Tahoe-26.4-and-later`，macOS 15.2 及以上用 '
     '`Sequoia-15.2-15.3` / `Sequoia-15.4-and-later`，macOS 14 用 `Sonoma-14.0-14.3` / `Sonoma-14.4-and-later`，macOS 27 用 '
     '`GoldenGate-27`。日常用 **Release**；**Debug** 保留反馈问题所需的诊断日志。',
     '放进 `EFI/OC/Kexts/`，在 `Kernel → Add` 里添加，每次启动只加载一份 Intel 无线驱动。一份配置同时引导两个系统时，各版本各自限定：Tahoe 26.0–26.3.x '
     '(`25.0.0`–`25.3.99`), Tahoe 26.4–26.x (`25.4.0`–`25.99.99`)，Sequoia 15.2–15.3.x (`24.2.0`–`24.3.99`), '
     'Sequoia 15.4–15.x (`24.4.0`–`24.99.99`)，Sonoma 14.0–14.3（`23.0.0`–`23.3.99`）、Sonoma '
     '14.4–14.x（`23.4.0`–`23.99.99`），Golden Gate `27.0.0`–`27.99.99`。',
     '不要与 OpenCore Legacy Patcher 的「Modern Wireless」根补丁或任何 IO80211 / Skywalk 替换混用：本驱动用的就是系统自带的无线栈。',
     '保留一份能启动的 EFI，先用 U 盘测试。'],
    boot_h3='启动参数',
    th_boot=['参数', '作用'],
    boot=['启用实验性 AWDL（包括 llw0）及对应网卡的固件路径，MLD 网卡同时启用常驻 GO。',
     '请求所在地的双字母国家码。在兼容的 IWX/IWM 固件上会使用 Intel OEM 测试模式 MCC 请求（受固件约 2 小时'
     '有效窗口与约 15 分钟冷却期限制，冷却期间会回落 `00` 且收不到信标；日常建议移除该参数，让 LAR 自动从周边 AP '
     '学习国家码）。',
     '在 WCL 目标上关闭 HE/EHT，固件支持时默认开启。',
     '可选地在符合条件的 WPA2/WPA3 过渡网络选择 WPA2 个人级，默认关闭，不适用于 6 GHz 与 MLO。',
     '开启详细驱动日志，Debug 构建已包含详细日志。'],
    cont_h2='接续互通',
    hot_h3='即时热点',
    hot_p='即时热点通过蓝牙发现与唤起、Wi-Fi 定向扫描和原生认证建立连接。BE200 在 macOS 26.7 上已有连接 iPhone 热点的实测记录，自动发现、重新连接及持续稳定性仍在验证。',
    awdl_h3='隔空投送（AWDL）',
    awdl_p='`awdl0` 已经创建，由 macOS 自己的 AWDL 协议栈驱动。隔空投送要求网卡一边留在你的网络上，一边在 AWDL 信道上监听。除 AX411 外所有 Intel 网卡都是单射频（Wi-Fi 7 的 eMLSR 也是单射频），由固件在两者之间分时：',
    awdl_li=['**AX 系列**（非 MLD 固件）：常驻监听器，有自己的信道上下文，与 [ForbiddenItlwm](forbidden) 在 AX211 上实现双向隔空的做法相同。',
     '**BE 系列**（MLD 固件）使用常驻 P2P GO，管理帧、组播和对端数据使用独立队列。前台扫描释放 GO 上下文，跨信道后台扫描按需释放；AWDL 可用窗口为普通 Wi-Fi '
     '保留主信道时间。未关联 Wi-Fi 时的工作状态及持续隔空传输仍待实机验证。',
     '**iwm 网卡**（7000、8000 和 9000 系列）在连上 Wi-Fi 后启动常驻监听器。新增型号仍待实机验证。',
     '**支持 PAN 和 P2P 的 iwn 网卡**（先验证 6205、6235）：连接信道 6 的 Wi-Fi，并加 `-itlawdl` 启动。同信道隔空投送待实机验证。'],
    awdl_p2='隔空投送需要蓝牙 LE 广播与扫描正常工作。[Eric-BlueToolFixup](bt_releases) 提供可选的 Intel BLE 补丁并独立发版。AWDL 路径使用 macOS 原生对端缓存与接口布局检查，设备发现、可用窗口调度和数据传输仍处于实验阶段。',
    rep_h2='反馈问题',
    rep_p='用 Debug 包，复现前运行 `Collect-EricWirelessDiagnostics.command`。到 [GitHub Issue](issues) 写明网卡、对端设备和实测结果。含网络元数据的 ZIP 请私下发送。',
    rep_btn='提交 Issue',
    build_h2='编译', copy='复制', copied='已复制',
    build_p='使用 Xcode 与固定版本的 MacKernelSDK 编译。Golden Gate 目标可嵌入只读 802.1X 兼容层，补足 macOS 27 缺少的用户态组件；固定输入和构建命令见 [GoldenGate.md](goldengate)。[BE200.md](be200md) 说明固件选择、MLD 链路和 AWDL 共存机制；[WPA3-Enterprise.md](enterprise) 说明认证模式、密码套件、PMK 下发及硬件限制。',
    lic_h2='许可',
    lic_p='GPL-2.0，沿袭 itlwm。Intel 固件按其自身许可分发，见 [Intel 固件许可](fwlicense)。全文：[LICENSE](license)。',
    foot=['仓库', 'Releases', 'Issues'],
)

S['zh-Hant'] = dict(
    title='Eric-AirportItlwm：Intel 無線網卡的 macOS 原生驅動程式，從 802.11n 到 Wi-Fi 7',
    skip='跳到內文', menu='選單', nav_aria='目錄',
    nav=['功能', '網卡', '安裝', '連續互通', '回報', '編譯', '源流', '授權'],
    eyebrow='開放原始碼 · GPL-2.0 · x86_64',
    h1='Intel 無線網卡的 macOS 原生驅動程式，從 802.11n 到 Wi-Fi 7',
    sub='macOS 14 Sonoma 至 27 Golden Gate · WPA3 · 6 GHz · 802.11be · BE200 / BE201 以及 itlwm 支援的所有網卡',
    lead='Eric-AirportItlwm 透過 macOS 原生 Wi-Fi 介面連接 Intel 無線網卡，在 itlwm 基礎上提供 Wi-Fi 7、6 GHz、WPA3 個人級與企業級驗證，以及實驗性的 AirDrop 和即時熱點支援。韌體隨 kext 內建。',
    cta=['前往 Releases 下載', 'GitHub 儲存庫', 'Issues'],
    star='如果覺得好用，歡迎在 [GitHub](repo) 上點個 ⭐ Star，讓更多使用 Intel 網卡的人看到。',
    credit='基於 [itlwm](itlwm) 與 [laobamac/itlwm](laobamac)。請見[源流與致謝](#lineage)。',
    stats=['連線速率', '傳送', '接收', '實機'],
    note='BE200 使用 TP-Link Archer BE550 Pro 和本專案[Fix31版本](fix31)實測：macOS 26.7.3，6 GHz，320 MHz，雙串流。',
    lin_h2='源流與致謝',
    lin_big='本專案的存在完全仰賴他人的原始碼。它保留 itlwm 與 AirportItlwm 的全部內容並在其上增加功能，並非取代。感謝下列所有人。',
    chain=['[zxystd](zxystd) / [OpenIntelWireless](itlwm)', 'Tahoe/Sequoia 原生 Apple 無線介面', '本儲存庫'],
    lin_flow='[zxystd](zxystd) / [OpenIntelWireless](itlwm) 的 **itlwm** → [laobamac/itlwm](laobamac)（Tahoe/Sequoia 原生 Apple 無線介面）→ 本儲存庫：保留以上全部，並新增 Wi-Fi 7 傳輸層與 MLD 韌體路徑、WPA3 SAE/H2E 與 OWE、6 GHz、320 MHz 和多連結，依 Linux `iwlwifi`（`mld`、`mvm`）與 `mac80211` 逐條指令實作。',
    cred_h3='致謝',
    cred=['[zxystd](zxystd) 與 [OpenIntelWireless](oiw)：itlwm、macOS 14 Sonoma 的 AirportItlwm，以及 iwn/iwm/iwx HAL',
     '[laobamac](laobamac)：Tahoe 與 Sequoia 的原生 IO80211 / Skywalk / WCL 介面，以及審閱與指導',
     '[OpenBSD](openbsd)、Stefan Sperling 與貢獻者：net80211（含源自 FreeBSD 的部分）、iwn、iwm、iwx 與 SAE 實作',
     '[BearSSL](bearssl)，Thomas Pornin：SAE 所用的 P-256 運算',
     '[Linux iwlwifi 與 mac80211](linux)：每條韌體指令的行為參照',
     '[hostap / wpa_supplicant](hostap)：SAE、RSNXE 與交握行為參照',
     '[retropineaple/ForbiddenItlwm](forbidden)：Intel 網卡上的 AWDL；AX 監聽器與 AWDL 介面表檢查參照它',
     '[crazyhulk](crazyhulk)：AWDL 介面的前期工作與 BlueToolFixup 的 BLE 修補',
     '[SimpleBCM](simplebcm) 貢獻者與 Apple：Golden Gate 802.1X 元件輸入、[Apple EAP8021X](apple_eap8021x) 原始碼，以及 Tahoe 26.7.3 隨附的 Apple 簽署 awdl_d2d.bundle。',
     '[seemoo-lab/owl](owl)：開源 AWDL 實作，作為協定參照',
     '[Acidanthera](acidanthera)：MacKernelSDK、Lilu、BrcmPatchRAM / BlueToolFixup',
     'Mieze：macOS 接收路徑方面的指導',
     'itlwm 原有致謝的專案：[Black80211-Catalina](blackcat)、[black80211](black80211)、[Voodoo80211](voodoo)、usr-sse2 '
     '等',
     'Intel：韌體，依 [Intel 韌體授權](fwlicense)散布',
     '所有提供路由器、硬體與日誌的測試者'],
    works_h2='功能',
    th_works=['功能', '網卡', '狀態'],
    ok='可用', dev='開發中',
    cards_all='全部', cards_ac='AC 及以上', cards_axbe='AX、BE', cards_ax210='AX210/AX211/AX411、BE', cards_be='BE',
    cards_awdl='iwn（PAN）、iwm、AX、BE',
    works=[
     ('WPA2 個人級、WPA2 企業級（PEAP）、WPA2/WPA3 過渡網路', 'all', 'ok', ''),
     ('WPA3-Enterprise 128-bit / Suite-B-192', 'all', 'dev', '依網卡與韌體密碼套件能力開放，實機驗證及 Apple PMK 傳遞待確認'),
     ('WPA3 個人級（SAE、H2E）、增強型開放網路（OWE）', 'all', 'ok', 'BE200 實機'),
     ('802.11ac（VHT）、160 MHz', 'ac', 'ok', ''),
     ('802.11ax（HE）', 'axbe', 'ok', ''),
     ('6 GHz', 'ax210', 'ok', 'BE200 實機'),
     ('802.11be (EHT), 320 MHz', 'be', 'ok', 'BE200 實機'),
     ('Multi-link (MLO / eMLSR)', 'be', 'dev', '已實作韌體鏈路選擇與 eMLSR，實機驗證待完成'),
     ('睡眠喚醒、韌體出錯自動恢復', 'all', 'ok', ''),
     ('AirDrop 隔空投送 / AWDL', 'awdl', 'dev', 'BE200/macOS 26.7 已觀測到原生對端快取與雙向預配對，AirDrop 清單仍為空'),
     ('即時熱點（在 Wi-Fi 選單中直接連接 iPhone）', 'all', 'dev', '')],
    cards_h2='支援的網卡',
    th_cards=['世代', '型號', 'PCI 裝置 ID（`8086:xxxx`）', '驅動層 / 韌體'],
    see_plist='請見 [Info.plist](plist)',
    cards_p='所有網卡的韌體都已內建。BE 系列依硬體版本選擇韌體，先嘗試最高的已適配 API。暫不支援：Wi-Fi 7 的「SC」世代（BE211/BE213，`6E70` `D240` `D340` `E340` `E440` `9327`），它需要本專案尚未提供的韌體。',
    install_h2='安裝',
    steps=['在 [Releases](releases) 下載對應系統的套件：macOS 26 使用 `Tahoe-26.0-26.3` / `Tahoe-26.4-and-later`，macOS 15.2 '
     '以上使用 `Sequoia-15.2-15.3` / `Sequoia-15.4-and-later`，macOS 14 使用 `Sonoma-14.0-14.3` / `Sonoma-14.4-and-later`，macOS 27 '
     '使用 `GoldenGate-27`。日常使用 **Release**；**Debug** 保留回報問題所需的診斷日誌。',
     '放進 `EFI/OC/Kexts/`，並在 `Kernel → Add` 中加入，每次開機只載入一份 Intel 無線驅動。同一份設定同時開機兩個系統時，各版本各自限定：Tahoe '
     '26.0–26.3.x (`25.0.0`–`25.3.99`), Tahoe 26.4–26.x (`25.4.0`–`25.99.99`)，Sequoia 15.2–15.3.x '
     '(`24.2.0`–`24.3.99`), Sequoia 15.4–15.x (`24.4.0`–`24.99.99`)，Sonoma 14.0–14.3 (`23.0.0`–`23.3.99`), '
     'Sonoma 14.4–14.x (`23.4.0`–`23.99.99`)，Golden Gate `27.0.0`–`27.99.99`。',
     '不要與 OpenCore Legacy Patcher 的「Modern Wireless」根修補或任何 IO80211 / Skywalk 替換混用：本驅動使用的就是系統內建的無線堆疊。',
     '保留一份可以開機的 EFI，先用隨身碟測試。'],
    boot_h3='開機參數',
    th_boot=['參數', '作用'],
    boot=['啟用實驗性 AWDL（包括 llw0）與對應網卡的韌體路徑，MLD 網卡同時啟用常駐 GO。',
     '請求所在地的雙字母國家碼，可用頻道仍受韌體法規權限約束。',
     '在 WCL 目標上關閉 HE/EHT，韌體支援時預設開啟。',
     '選擇在符合條件的 WPA2/WPA3 過渡網路使用 WPA2 個人級，預設關閉，不適用於 6 GHz 及 MLO。',
     '開啟詳細驅動紀錄，Debug 已包含詳細紀錄。'],
    cont_h2='連續互通',
    hot_h3='即時熱點',
    hot_p='即時熱點透過藍牙探索與喚醒、Wi-Fi 定向掃描及原生驗證建立連線。BE200 在 macOS 26.7 上已有連接 iPhone 熱點的實測紀錄，自動探索、重新連線與持續穩定性仍在驗證。',
    awdl_h3='AirDrop 隔空投送（AWDL）',
    awdl_p='`awdl0` 已經建立，由 macOS 自己的 AWDL 協定堆疊驅動。AirDrop 要求網卡一邊留在你的網路上，一邊在 AWDL 頻道上監聽。除 AX411 之外，所有 Intel 網卡都是單射頻（Wi-Fi 7 的 eMLSR 也是單射頻），由韌體在兩者之間分時：',
    awdl_li=['**AX 系列**（非 MLD 韌體）：常駐監聽器，擁有自己的頻道上下文，與 [ForbiddenItlwm](forbidden) 在 AX211 上實現雙向 AirDrop 的做法相同。',
     '**BE 系列**（MLD 韌體）使用常駐 P2P GO，管理訊框、群播及對端資料使用獨立佇列。前景掃描釋放 GO 上下文，跨頻道背景掃描按需釋放；AWDL 可用視窗為一般 Wi-Fi '
     '保留主頻道時間。未連接 Wi-Fi 時的運作及持續 AirDrop 傳輸仍待實機驗證。',
     '**iwm 網卡**（7000、8000 和 9000 系列）在連上 Wi-Fi 後啟動常駐監聽器。新增型號仍待實機驗證。',
     '**支援 PAN 和 P2P 的 iwn 網卡**（先驗證 6205、6235）：連線至頻道 6 的 Wi-Fi，並加上 `-itlawdl` 啟動。同頻道的 AirDrop 仍待實機驗證。'],
    awdl_p2='AirDrop 需要藍牙 LE 廣播與掃描正常運作。[Eric-BlueToolFixup](bt_releases) 提供可選的 Intel BLE 修補並獨立發行。AWDL 使用 macOS 原生對端快取與介面配置檢查，裝置探索、可用視窗排程及資料傳輸仍在實驗階段。',
    rep_h2='回報問題',
    rep_p='用 Debug 套件，重現前執行 `Collect-EricWirelessDiagnostics.command`。到 [GitHub Issue](issues) 寫明網卡、對端裝置及實測結果。含網路中繼資料的 ZIP 請私下傳送。',
    rep_btn='提交 Issue',
    build_h2='編譯', copy='複製', copied='已複製',
    build_p='使用 Xcode 與固定版本的 MacKernelSDK 編譯。Golden Gate 目標可嵌入唯讀 802.1X 相容層，補足 macOS 27 缺少的使用者空間元件；固定輸入與建置命令請見 [GoldenGate.md](goldengate)。[BE200.md](be200md) 說明韌體選擇、MLD 鏈路及 AWDL 共存機制；[WPA3-Enterprise.md](enterprise) 說明驗證模式、密碼套件、PMK 傳遞及硬體限制。',
    lic_h2='授權',
    lic_p='GPL-2.0，沿襲 itlwm。Intel 韌體依其自身授權散布，請見 [Intel 韌體授權](fwlicense)。全文：[LICENSE](license)。',
    foot=['儲存庫', 'Releases', 'Issues'],
)

S['de'] = dict(
    title='Eric-AirportItlwm: natives macOS-WLAN für Intel-Karten, von 802.11n bis Wi-Fi 7',
    skip='Zum Inhalt springen', menu='Menü', nav_aria='Abschnitte',
    nav=['Funktionen', 'Karten', 'Installation', 'Continuity', 'Fehler melden', 'Bauen', 'Herkunft', 'Lizenz'],
    eyebrow='Open Source · GPL-2.0 · x86_64',
    h1='Natives macOS-WLAN für Intel-Karten, von 802.11n bis Wi-Fi 7',
    sub='macOS 14 Sonoma bis 27 Golden Gate · WPA3 · 6 GHz · 802.11be · BE200 / BE201 und alle Karten, die itlwm unterstützt',
    lead='Eric-AirportItlwm verbindet Intel-WLAN-Karten über die native macOS-WLAN-Oberfläche. Es erweitert itlwm um Wi-Fi 7, 6 GHz, WPA3-Personal und WPA3-Enterprise sowie experimentelle Unterstützung für AirDrop und Instant Hotspot. Die Firmware ist im Kext enthalten.',
    cta=['Von Releases herunterladen', 'Auf GitHub ansehen', 'Issues'],
    star='Wenn der Treiber bei dir läuft, freue ich mich über einen ⭐ auf [GitHub](repo): So finden ihn mehr Intel-Nutzer.',
    credit='Aufgebaut auf [itlwm](itlwm) und [laobamac/itlwm](laobamac). Siehe [Herkunft und Danksagung](#lineage).',
    stats=['Verbindungsrate', 'Senden', 'Empfangen', 'auf echter Hardware'],
    note='BE200-Messung mit TP-Link Archer BE550 Pro und dem [Fix31-Build](fix31) dieses Projekts: macOS 26.7.3, 6 GHz, 320 MHz, zwei Streams.',
    lin_h2='Herkunft und Danksagung',
    lin_big='Dieses Projekt gibt es nur wegen des Quellcodes anderer. Es behält alles von itlwm und AirportItlwm und erweitert es, ersetzt es aber nicht. Vielen Dank an alle unten Genannten.',
    chain=['[zxystd](zxystd) / [OpenIntelWireless](itlwm)',
     'Die native Apple-WLAN-Schnittstelle für Tahoe/Sequoia',
     'Dieses Repository'],
    lin_flow='**itlwm** von [zxystd](zxystd) / [OpenIntelWireless](itlwm) → [laobamac/itlwm](laobamac) (die native Apple-WLAN-Schnittstelle für Tahoe/Sequoia) → dieses Repository: behält alles davon und ergänzt die Wi-Fi-7-Transportschicht und den MLD-Firmwarepfad, WPA3 SAE/H2E und OWE, 6 GHz, 320 MHz und Multi-Link, Befehl für Befehl nach Linux `iwlwifi` (`mld`, `mvm`) und `mac80211`.',
    cred_h3='Danksagung',
    cred=['[zxystd](zxystd) und [OpenIntelWireless](oiw): itlwm, AirportItlwm für macOS 14 Sonoma und die iwn/iwm/iwx-HALs',
     '[laobamac](laobamac): die native IO80211-/Skywalk-/WCL-Schnittstelle für Tahoe und Sequoia sowie '
     'Durchsicht und Anleitung',
     '[OpenBSD](openbsd), Stefan Sperling und Mitwirkende: net80211 (einschließlich FreeBSD-abgeleiteter Teile), iwn, iwm, iwx und die '
     'SAE-Implementierung',
     '[BearSSL](bearssl), Thomas Pornin: P-256-Arithmetik für SAE',
     '[Linux iwlwifi und mac80211](linux): das Referenzverhalten für jeden Firmware-Befehl',
     '[hostap / wpa_supplicant](hostap): Referenz für SAE, RSNXE und Handshake-Verhalten',
     '[retropineaple/ForbiddenItlwm](forbidden): AWDL auf Intel-Karten; der AX-Listener und die Prüfung der '
     'AWDL-Tabelle folgen diesem Projekt',
     '[crazyhulk](crazyhulk): Vorarbeit an der AWDL-Schnittstelle und die BLE-Patches für BlueToolFixup',
     '[SimpleBCM](simplebcm)-Mitwirkende und Apple: Golden-Gate-802.1X-Komponenten, [Apple-EAP8021X-Quellcode](apple_eap8021x) und das von Apple signierte awdl_d2d.bundle aus Tahoe 26.7.3.',
     '[seemoo-lab/owl](owl): offene AWDL-Implementierung als Protokollreferenz',
     '[Acidanthera](acidanthera): MacKernelSDK, Lilu, BrcmPatchRAM / BlueToolFixup',
     'Mieze, für Hinweise zum Empfangspfad unter macOS',
     'Die Projekte, die itlwm nennt: [Black80211-Catalina](blackcat), [black80211](black80211), '
     '[Voodoo80211](voodoo), usr-sse2 und andere',
     'Intel, für die Firmware, verteilt unter [Intels Firmware-Lizenz](fwlicense)',
     'Alle, die Router, Hardware und Logs beigesteuert haben'],
    works_h2='Funktionen',
    th_works=['Funktion', 'Karten', 'Status'],
    ok='Funktioniert', dev='In Entwicklung',
    cards_all='alle', cards_ac='AC und neuer', cards_axbe='AX und BE', cards_ax210='AX210/AX211/AX411, BE', cards_be='BE',
    cards_awdl='iwn (PAN), iwm, AX, BE',
    works=[
     ('WPA2-Personal, WPA2-Enterprise (PEAP), WPA2/WPA3-Übergangsnetze', 'all', 'ok', ''),
     ('WPA3-Enterprise 128-bit / Suite-B-192',
      'all',
      'dev',
      'abhängig von Adapter-/Firmware-Chiffren; Hardwareauthentifizierung und Apple-PMK-Übergabe '
      'ausstehend'),
     ('WPA3-Personal (SAE, H2E), Enhanced Open (OWE)', 'all', 'ok', 'an einer BE200'),
     ('802.11ac (VHT), 160 MHz', 'ac', 'ok', ''),
     ('802.11ax (HE)', 'axbe', 'ok', ''),
     ('6 GHz', 'ax210', 'ok', 'an einer BE200'),
     ('802.11be (EHT), 320 MHz', 'be', 'ok', 'BE200-Hardwaremessung'),
     ('Multi-link (MLO / eMLSR)',
      'be',
      'dev',
      'Firmware-Linkauswahl und eMLSR implementiert; Hardwareprüfung ausstehend'),
     ('Ruhezustand und Aufwachen, Wiederherstellung nach Firmware-Fehlern', 'all', 'ok', ''),
     ('AirDrop / AWDL',
      'awdl',
      'dev',
      'nativer Peer-Cache und beidseitige Vorabkopplung auf BE200/macOS 26.7 beobachtet; AirDrop-Liste '
      'bleibt leer'),
     ('Instant Hotspot (iPhone im WLAN-Menü)', 'all', 'dev', '')],
    cards_h2='Unterstützte Karten',
    th_cards=['Generation', 'Karten', 'PCI-Geräte-IDs (`8086:xxxx`)', 'HAL / Firmware'],
    see_plist='siehe [Info.plist](plist)',
    cards_p='Die Firmware jeder Karte ist in der Kext enthalten. Bei der BE-Familie wählt die Hardware-Revision die Firmware aus, und die höchste angepasste API wird zuerst versucht. Noch nicht unterstützt: die „SC“-Generation von Wi-Fi 7 (BE211/BE213, `6E70` `D240` `D340` `E340` `E440` `9327`), die Firmware braucht, die dieses Projekt nicht mitliefert.',
    install_h2='Installation',
    steps=['Lade das Paket für dein macOS von [Releases](releases) herunter: `Tahoe-26.0-26.3` / '
     '`Tahoe-26.4-and-later` für macOS 26, `Sequoia-15.2-15.3` / `Sequoia-15.4-and-later` für macOS 15.2 '
     'oder neuer, `Sonoma-14.0-14.3` / `Sonoma-14.4-and-later` für macOS 14, `GoldenGate-27` für macOS 27. **Release** '
     'für den Alltag; **Debug** behält die Diagnose-Logs, die ein Fehlerbericht braucht.',
     'Lege die Kext in `EFI/OC/Kexts/` und trage sie unter `Kernel → Add` ein. Lade pro Start nur eine '
     'Intel-WLAN-Kext. Startet eine Konfiguration beide Systeme, begrenze jede Kext auf ihr System: Tahoe '
     '26.0–26.3.x (`25.0.0`–`25.3.99`), Tahoe 26.4–26.x (`25.4.0`–`25.99.99`), Sequoia 15.2–15.3.x '
     '(`24.2.0`–`24.3.99`), Sequoia 15.4–15.x (`24.4.0`–`24.99.99`), Sonoma 14.0–14.3 (`23.0.0`–`23.3.99`), '
     'Sonoma 14.4–14.x (`23.4.0`–`23.99.99`), Golden Gate `27.0.0`–`27.99.99`.',
     'Kombiniere sie nicht mit den „Modern Wireless“-Root-Patches von OpenCore Legacy Patcher oder einem '
     'Ersatz für IO80211 / Skywalk: Dieser Treiber nutzt den WLAN-Stack des Systems selbst.',
     'Bewahre eine startfähige Kopie deiner EFI auf und teste zuerst mit einem USB-Stick.'],
    boot_h3='Boot-Argumente',
    th_boot=['Argument', 'Wirkung'],
    boot=['Experimentelles AWDL einschließlich llw0 und den Firmwarepfad des Adapters aktivieren; bei MLD auch den dauerhaften GO.',
     'Lokalen zweistelligen Ländercode anfordern. Die Firmware setzt die regulatorischen Grenzen.',
     'HE/EHT für WCL-Ziele abschalten; bei Firmwareunterstützung standardmäßig aktiv.',
     'WPA2-Personal für geeignete WPA2/WPA3-Übergangsnetze auswählen. Standardmäßig aus; nicht für 6 GHz '
     'oder MLO.',
     'Ausführliche Treiberprotokolle aktivieren. Debug enthält sie bereits.'],
    cont_h2='Continuity',
    hot_h3='Instant Hotspot',
    hot_p='Instant Hotspot nutzt Bluetooth-Erkennung und Aktivierung, gezielte WLAN-Scans und native Authentifizierung. Ein BE200 hat sich unter macOS 26.7 mit einem iPhone-Hotspot verbunden. Automatische Erkennung, Wiederverbindung und Dauerbetrieb werden weiter geprüft.',
    awdl_h3='AirDrop (AWDL)',
    awdl_p='`awdl0` wird angelegt und vom AWDL-Stack von macOS selbst betrieben. Für AirDrop muss die Karte auf dem AWDL-Kanal lauschen und zugleich in deinem Netz bleiben. Jede Intel-Karte außer der AX411 hat nur ein Funkmodul (auch das eMLSR von Wi-Fi 7 ist ein einzelnes Funkmodul), deshalb teilt die Firmware die Zeit auf beide auf:',
    awdl_li=['**AX-Karten** (Firmware ohne MLD): ein dauerhafter Listener mit eigenem Kanalkontext, so wie '
     '[ForbiddenItlwm](forbidden) ihn auf der AX211 betreibt, mit AirDrop in beide Richtungen.',
     '**BE-Karten** (MLD-Firmware) verwenden einen dauerhaften P2P GO mit getrennten Verwaltungs-, '
     'Multicast- und Peer-Warteschlangen. Vordergrundscans geben den GO-Kontext frei, Hintergrundscans auf '
     'anderen Kanälen bei Bedarf. AWDL-Zeitfenster reservieren Zeit auf dem Infrastrukturkanal. Betrieb '
     'ohne WLAN-Verbindung und dauerhafte AirDrop-Übertragungen müssen noch am Gerät geprüft werden.',
     '**iwm-Karten** (Serien 7000, 8000 und 9000): Der dauerhafte Listener startet nach dem Verbinden mit '
     'dem WLAN. Für die neu hinzugekommenen Modelle stehen Praxistests aus.',
     '**iwn-Karten mit PAN und P2P** (zunächst 6205 und 6235): WLAN auf Kanal 6 verwenden und mit '
     '`-itlawdl` starten. Der AirDrop-Betrieb auf diesem Kanal muss noch auf echter Hardware geprüft '
     'werden.'],
    awdl_p2='AirDrop benötigt funktionierende Bluetooth-LE-Werbung und -Suche. [Eric-BlueToolFixup](bt_releases) bietet optionale Intel-BLE-Patches als separate Veröffentlichung. AWDL nutzt den nativen macOS-Peer-Cache und prüft das Schnittstellenlayout. Erkennung, Zeitfensterplanung und Datenübertragung sind experimentell.',
    rep_h2='Fehler melden',
    rep_p='Starte vor dem Reproduzieren `Collect-EricWirelessDiagnostics.command` aus dem Debug-Paket. Melde Adapter, Gegenstelle und Ergebnis im [GitHub-Issue](issues). ZIP-Dateien mit Netzwerkdaten privat senden.',
    rep_btn='Issue öffnen',
    build_h2='Bauen', copy='Kopieren', copied='Kopiert',
    build_p='Mit Xcode und dem festgelegten MacKernelSDK bauen. Das Golden-Gate-Ziel kann ein schreibgeschütztes 802.1X-Kompatibilitäts-Overlay für fehlende macOS-27-Benutzerkomponenten einbetten; festgelegte Eingaben und Build-Befehl stehen in [GoldenGate.md](goldengate). [BE200.md](be200md) beschreibt Firmware, MLD-Links und AWDL-Koexistenz. [WPA3-Enterprise.md](enterprise) erläutert Authentifizierung, Verschlüsselungsverfahren, PMK-Übergabe und Hardwaregrenzen.',
    lic_h2='Lizenz',
    lic_p='GPL-2.0, von itlwm übernommen. Die Intel-Firmware wird unter ihrer eigenen Lizenz verteilt: siehe [Intels Firmware-Lizenz](fwlicense). Volltext: [LICENSE](license).',
    foot=['Repository', 'Releases', 'Issues'],
)

S['fr'] = dict(
    title='Eric-AirportItlwm : le Wi-Fi natif de macOS pour les cartes Intel, du 802.11n au Wi-Fi 7',
    skip='Aller au contenu', menu='Menu', nav_aria='Sections',
    nav=['Fonctions', 'Cartes', 'Installation', 'Continuité', 'Signaler', 'Compiler', 'Origines', 'Licence'],
    eyebrow='Open source · GPL-2.0 · x86_64',
    h1='Le Wi-Fi natif de macOS pour les cartes Intel, du 802.11n au Wi-Fi 7',
    sub='de macOS 14 Sonoma à 27 Golden Gate · WPA3 · 6 GHz · 802.11be · BE200 / BE201 et toutes les cartes prises en charge par itlwm',
    lead='Eric-AirportItlwm connecte les cartes Wi-Fi Intel via l’interface Wi-Fi native de macOS. Il étend itlwm avec le Wi-Fi 7, la bande 6 GHz, WPA3-Personal et WPA3-Enterprise, ainsi qu’une prise en charge expérimentale d’AirDrop et d’Instant Hotspot. Le firmware est inclus dans le kext.',
    cta=['Télécharger depuis Releases', 'Voir sur GitHub', 'Issues'],
    star="Si le pilote vous est utile, une ⭐ sur [GitHub](repo) aide d'autres utilisateurs d'Intel à le trouver.",
    credit='Construit sur [itlwm](itlwm) et [laobamac/itlwm](laobamac). Voir [origines et remerciements](#lineage).',
    stats=['débit de liaison', 'émission', 'réception', 'sur matériel réel'],
    note='Mesure sur BE200 avec TP-Link Archer BE550 Pro et la version [Fix31](fix31) de ce projet : macOS 26.7.3, 6 GHz, 320 MHz, deux flux.',
    lin_h2='Origines et remerciements',
    lin_big="Ce projet n'existe que grâce au code source des autres. Il conserve tout itlwm et AirportItlwm et y ajoute des fonctions ; il ne les remplace pas. Merci à toutes les personnes citées ci-dessous.",
    chain=['[zxystd](zxystd) / [OpenIntelWireless](itlwm)',
     "L'interface sans fil native d'Apple pour Tahoe/Sequoia",
     'Ce dépôt'],
    lin_flow="**itlwm** de [zxystd](zxystd) / [OpenIntelWireless](itlwm) → [laobamac/itlwm](laobamac) (l'interface sans fil native d'Apple pour Tahoe/Sequoia) → ce dépôt : il conserve tout cela et ajoute la couche de transport Wi-Fi 7 et le chemin du micrologiciel MLD, WPA3 SAE/H2E et OWE, le 6 GHz, le 320 MHz et le multi-lien, en suivant Linux `iwlwifi` (`mld`, `mvm`) et `mac80211` commande par commande.",
    cred_h3='Remerciements',
    cred=['[zxystd](zxystd) et [OpenIntelWireless](oiw) : itlwm, AirportItlwm pour macOS 14 Sonoma et les HAL iwn/iwm/iwx',
     "[laobamac](laobamac) : l'interface native IO80211 / Skywalk / WCL pour Tahoe et Sequoia, ainsi que "
     'relectures et orientation',
     '[OpenBSD](openbsd), Stefan Sperling et les contributeurs : net80211 (y compris les portions issues de FreeBSD), iwn, iwm, iwx et '
     "l'implémentation de SAE",
     '[BearSSL](bearssl), Thomas Pornin : arithmétique P-256 pour SAE',
     '[Linux iwlwifi et mac80211](linux) : le comportement de référence pour chaque commande du '
     'micrologiciel',
     '[hostap / wpa_supplicant](hostap) : référence pour SAE, RSNXE et le comportement de la poignée de '
     'main',
     "[retropineaple/ForbiddenItlwm](forbidden) : AWDL sur les cartes Intel ; l'écouteur AX et la "
     "vérification de la table AWDL s'en inspirent",
     "[crazyhulk](crazyhulk) : travaux préparatoires sur l'interface AWDL et correctifs BLE de "
     'BlueToolFixup',
     'Contributeurs de [SimpleBCM](simplebcm) et Apple : composants 802.1X de Golden Gate, source [EAP8021X d’Apple](apple_eap8021x) et bundle awdl_d2d signé par Apple depuis Tahoe 26.7.3.',
     "[seemoo-lab/owl](owl) : implémentation ouverte d'AWDL, utilisée comme référence du protocole",
     '[Acidanthera](acidanthera) : MacKernelSDK, Lilu, BrcmPatchRAM / BlueToolFixup',
     'Mieze, pour ses conseils sur le chemin de réception sous macOS',
     'Les projets cités par itlwm : [Black80211-Catalina](blackcat), [black80211](black80211), '
     "[Voodoo80211](voodoo), usr-sse2 et d'autres",
     "Intel, pour le micrologiciel, distribué sous la [licence de micrologiciel d'Intel](fwlicense)",
     'Toutes les personnes qui ont fourni routeurs, matériel et journaux'],
    works_h2='Fonctions',
    th_works=['Fonction', 'Cartes', 'État'],
    ok='Fonctionne', dev='En développement',
    cards_all='toutes', cards_ac='AC et plus récentes', cards_axbe='AX et BE', cards_ax210='AX210/AX211/AX411, BE', cards_be='BE',
    cards_awdl='iwn (PAN), iwm, AX, BE',
    works=[
     ('WPA2 Personnel, WPA2 Entreprise (PEAP), réseaux de transition WPA2/WPA3', 'all', 'ok', ''),
     ('WPA3-Enterprise 128-bit / Suite-B-192',
      'all',
      'dev',
      'selon les capacités cryptographiques de la carte et du firmware; authentification et transmission '
      'PMK Apple à valider'),
     ('WPA3 Personnel (SAE, H2E), Enhanced Open (OWE)', 'all', 'ok', 'sur BE200'),
     ('802.11ac (VHT), 160 MHz', 'ac', 'ok', ''),
     ('802.11ax (HE)', 'axbe', 'ok', ''),
     ('6 GHz', 'ax210', 'ok', 'sur BE200'),
     ('802.11be (EHT), 320 MHz', 'be', 'ok', 'mesure sur BE200'),
     ('Multi-link (MLO / eMLSR)',
      'be',
      'dev',
      'sélection des liens firmware et eMLSR implémentés; validation matérielle à effectuer'),
     ('Veille et réveil, reprise après erreur du micrologiciel', 'all', 'ok', ''),
     ('AirDrop / AWDL',
      'awdl',
      'dev',
      'cache natif des pairs et préappairage bidirectionnel observés sur BE200/macOS 26.7; liste AirDrop '
      'encore vide'),
     ("Point d'accès instantané (iPhone dans le menu Wi-Fi)", 'all', 'dev', '')],
    cards_h2='Cartes prises en charge',
    th_cards=['Génération', 'Cartes', 'ID de périphérique PCI (`8086:xxxx`)', 'HAL / micrologiciel'],
    see_plist='voir [Info.plist](plist)',
    cards_p='Le micrologiciel de chaque carte est intégré à la kext. Pour la famille BE, la révision du matériel choisit le micrologiciel et l\'API adaptée la plus élevée est essayée en premier. Pas encore prise en charge : la génération « SC » du Wi-Fi 7 (BE211/BE213, `6E70` `D240` `D340` `E340` `E440` `9327`), qui exige un micrologiciel que ce projet ne fournit pas.',
    install_h2='Installation',
    steps=['Téléchargez le paquet correspondant à votre macOS depuis [Releases](releases) : `Tahoe-26.0-26.3` / '
     '`Tahoe-26.4-and-later` pour macOS 26, `Sequoia-15.2-15.3` / `Sequoia-15.4-and-later` pour macOS 15.2 '
     'ou ultérieur, `Sonoma-14.0-14.3` / `Sonoma-14.4-and-later` pour macOS 14, `GoldenGate-27` pour macOS 27. '
     '**Release** pour un usage quotidien ; **Debug** conserve les journaux de diagnostic dont un rapport a '
     'besoin.',
     "Placez la kext dans `EFI/OC/Kexts/` et ajoutez-la dans `Kernel → Add`. Ne chargez qu'une seule kext "
     'Wi-Fi Intel par démarrage. Si une même configuration démarre les deux systèmes, limitez chaque kext à '
     'son système : Tahoe 26.0–26.3.x (`25.0.0`–`25.3.99`), Tahoe 26.4–26.x (`25.4.0`–`25.99.99`), Sequoia '
     '15.2–15.3.x (`24.2.0`–`24.3.99`), Sequoia 15.4–15.x (`24.4.0`–`24.99.99`), Sonoma 14.0–14.3 '
     '(`23.0.0`–`23.3.99`), Sonoma 14.4–14.x (`23.4.0`–`23.99.99`), Golden Gate `27.0.0`–`27.99.99`.',
     "Ne la combinez pas avec les correctifs racine « Modern Wireless » d'OpenCore Legacy Patcher ni avec "
     "un remplacement d'IO80211 / Skywalk : ce pilote utilise la pile Wi-Fi du système elle-même.",
     "Gardez une copie amorçable de votre EFI et testez d'abord depuis une clé USB."],
    boot_h3='Arguments de démarrage',
    th_boot=['Argument', 'Effet'],
    boot=['Activer AWDL expérimental, y compris llw0, et le chemin firmware de la carte, avec le GO permanent sur MLD.',
     'Demander le code pays local à deux lettres. Les restrictions réglementaires du firmware restent '
     'applicables.',
     'Désactiver HE/EHT sur les cibles WCL; activé par défaut si le firmware le permet.',
     'Choisir WPA2-Personal sur les réseaux de transition WPA2/WPA3 compatibles. Désactivé par défaut; '
     'exclut 6 GHz et MLO.',
     'Activer les journaux détaillés, déjà inclus dans les versions Debug.'],
    cont_h2='Continuité',
    hot_h3="Point d'accès instantané",
    hot_p='Instant Hotspot utilise la détection et l’activation Bluetooth, les scans Wi-Fi ciblés et l’authentification native. Un BE200 sous macOS 26.7 s’est connecté au hotspot d’un iPhone. La détection automatique, la reconnexion et la stabilité restent en validation.',
    awdl_h3='AirDrop (AWDL)',
    awdl_p="`awdl0` est créée et c'est la pile AWDL de macOS elle-même qui la pilote. AirDrop exige que la carte écoute sur le canal AWDL tout en restant sur votre réseau. Toutes les cartes Intel sauf l'AX411 n'ont qu'une seule radio (l'eMLSR du Wi-Fi 7 est aussi une radio unique), si bien que le micrologiciel se partage le temps entre les deux :",
    awdl_li=['**Cartes AX** (micrologiciel sans MLD) : un écouteur permanent avec son propre contexte de canal, la '
     "construction que [ForbiddenItlwm](forbidden) fait tourner sur l'AX211 avec AirDrop dans les deux "
     'sens.',
     '**Cartes BE** (firmware MLD) utilisent un P2P GO permanent avec des files distinctes pour la gestion, '
     'le multicast et les pairs. Les scans au premier plan libèrent le contexte GO, les scans en '
     'arrière-plan sur d’autres canaux le libèrent si nécessaire. Les fenêtres AWDL réservent du temps au '
     'canal Wi-Fi principal. Le fonctionnement sans association Wi-Fi et les transferts AirDrop prolongés '
     'restent à valider.',
     '**Cartes iwm** (séries 7000, 8000 et 9000) : l’écouteur permanent démarre après la connexion au '
     'Wi-Fi. Les nouveaux modèles restent à vérifier sur le matériel.',
     '**Cartes iwn avec PAN et P2P** (6205 et 6235 en priorité) : se connecter au Wi-Fi sur le canal 6 et '
     'démarrer avec `-itlawdl`. AirDrop sur ce canal reste à valider sur le matériel.'],
    awdl_p2='AirDrop exige une diffusion et une détection Bluetooth LE fonctionnelles. [Eric-BlueToolFixup](bt_releases) fournit des correctifs Intel BLE optionnels, publiés séparément. AWDL utilise le cache natif des pairs et vérifie la disposition des interfaces macOS. La découverte, la planification des fenêtres et le transport restent expérimentaux.',
    rep_h2='Signaler un problème',
    rep_p="Lancez `Collect-EricWirelessDiagnostics.command` depuis le paquet Debug avant de reproduire le problème. Indiquez la carte, l'autre appareil et le résultat dans un [ticket GitHub](issues). Envoyez l'archive en privé si elle contient des métadonnées réseau.",
    rep_btn='Ouvrir un ticket',
    build_h2='Compiler', copy='Copier', copied='Copié',
    build_p='Compiler avec Xcode et la version fixée de MacKernelSDK. La cible Golden Gate peut intégrer une couche de compatibilité 802.1X en lecture seule pour les composants de l’espace utilisateur absents de macOS 27 ; les entrées épinglées et la commande figurent dans [GoldenGate.md](goldengate). [BE200.md](be200md) décrit le firmware, les liens MLD et la coexistence AWDL. [WPA3-Enterprise.md](enterprise) présente les modes d’authentification, les suites cryptographiques, la transmission de la PMK et les limites matérielles.',
    lic_h2='Licence',
    lic_p="GPL-2.0, héritée d'itlwm. Le micrologiciel Intel est distribué sous sa propre licence : voir la [licence de micrologiciel d'Intel](fwlicense). Texte complet : [LICENSE](license).",
    foot=['Dépôt', 'Releases', 'Issues'],
)

S['ru'] = dict(
    title='Eric-AirportItlwm: нативный Wi-Fi macOS для карт Intel, от 802.11n до Wi-Fi 7',
    skip='Перейти к содержимому', menu='Меню', nav_aria='Разделы',
    nav=['Возможности', 'Карты', 'Установка', 'Continuity', 'Сообщить', 'Сборка', 'Происхождение', 'Лицензия'],
    eyebrow='Открытый код · GPL-2.0 · x86_64',
    h1='Нативный Wi-Fi macOS для карт Intel, от 802.11n до Wi-Fi 7',
    sub='macOS 14 Sonoma — 27 Golden Gate · WPA3 · 6 ГГц · 802.11be · BE200 / BE201 и все карты, которые поддерживает itlwm',
    lead='Eric-AirportItlwm подключает карты Intel через штатный интерфейс Wi-Fi macOS. Драйвер расширяет itlwm поддержкой Wi-Fi 7, 6 ГГц, WPA3-Personal и WPA3-Enterprise, а также экспериментальными AirDrop и Instant Hotspot. Прошивки включены в kext.',
    cta=['Скачать в Releases', 'Открыть на GitHub', 'Issues'],
    star='Если драйвер вам помог, поставьте ⭐ на [GitHub](repo): так его найдут другие владельцы карт Intel.',
    credit='Основано на [itlwm](itlwm) и [laobamac/itlwm](laobamac). См. [происхождение и благодарности](#lineage).',
    stats=['скорость соединения', 'передача', 'приём', 'на реальном железе'],
    note='BE200: тест с TP-Link Archer BE550 Pro и сборкой [Fix31](fix31) этого проекта — macOS 26.7.3, 6 ГГц, 320 МГц, два потока.',
    lin_h2='Происхождение и благодарности',
    lin_big='Этот проект существует только благодаря чужому исходному коду. Он сохраняет всё из itlwm и AirportItlwm и дополняет это, а не заменяет. Спасибо всем, кто назван ниже.',
    chain=['[zxystd](zxystd) / [OpenIntelWireless](itlwm)',
     'Нативный беспроводной интерфейс Apple для Tahoe/Sequoia',
     'Этот репозиторий'],
    lin_flow='**itlwm** от [zxystd](zxystd) / [OpenIntelWireless](itlwm) → [laobamac/itlwm](laobamac) (нативный беспроводной интерфейс Apple для Tahoe/Sequoia) → этот репозиторий: сохраняет всё перечисленное и добавляет транспорт Wi-Fi 7 и путь прошивки MLD, WPA3 SAE/H2E и OWE, 6 ГГц, 320 МГц и multi-link, реализуя команду за командой по Linux `iwlwifi` (`mld`, `mvm`) и `mac80211`.',
    cred_h3='Благодарности',
    cred=['[zxystd](zxystd) и [OpenIntelWireless](oiw): itlwm, AirportItlwm для macOS 14 Sonoma и HAL iwn/iwm/iwx',
     '[laobamac](laobamac): нативный интерфейс IO80211 / Skywalk / WCL для Tahoe и Sequoia, а также '
     'рецензирование и наставничество',
     '[OpenBSD](openbsd), Stefan Sperling и участники: net80211 (включая части из FreeBSD), iwn, iwm, iwx и реализация SAE',
     '[BearSSL](bearssl), Thomas Pornin: арифметика P-256 для SAE',
     '[Linux iwlwifi и mac80211](linux): эталонное поведение для каждой команды прошивки',
     '[hostap / wpa_supplicant](hostap): эталон для SAE, RSNXE и поведения рукопожатия',
     '[retropineaple/ForbiddenItlwm](forbidden): AWDL на картах Intel; AX-слушатель и проверка таблицы AWDL '
     'следуют этому проекту',
     '[crazyhulk](crazyhulk): предварительная работа над интерфейсом AWDL и BLE-патчи для BlueToolFixup',
     'Участники [SimpleBCM](simplebcm) и Apple: компоненты Golden Gate 802.1X, исходный код [Apple EAP8021X](apple_eap8021x) и подписанный Apple bundle awdl_d2d из Tahoe 26.7.3.',
     '[seemoo-lab/owl](owl): открытая реализация AWDL, использованная как справочник по протоколу',
     '[Acidanthera](acidanthera): MacKernelSDK, Lilu, BrcmPatchRAM / BlueToolFixup',
     'Mieze — за советы по пути приёма в macOS',
     'Проекты, которые упоминает itlwm: [Black80211-Catalina](blackcat), [black80211](black80211), '
     '[Voodoo80211](voodoo), usr-sse2 и другие',
     'Intel — за прошивку, распространяемую по [лицензии на прошивки Intel](fwlicense)',
     'Все, кто предоставил роутеры, оборудование и журналы'],
    works_h2='Возможности',
    th_works=['Функция', 'Карты', 'Состояние'],
    ok='Работает', dev='В разработке',
    cards_all='все', cards_ac='AC и новее', cards_axbe='AX и BE', cards_ax210='AX210/AX211/AX411, BE', cards_be='BE',
    cards_awdl='iwn (PAN), iwm, AX, BE',
    works=[
     ('WPA2 Personal, WPA2 Enterprise (PEAP), переходные сети WPA2/WPA3', 'all', 'ok', ''),
     ('WPA3-Enterprise 128-bit / Suite-B-192',
      'all',
      'dev',
      'зависит от шифров адаптера и прошивки; аутентификация и передача PMK Apple ещё проверяются'),
     ('WPA3 Personal (SAE, H2E), Enhanced Open (OWE)', 'all', 'ok', 'на BE200'),
     ('802.11ac (VHT), 160 МГц', 'ac', 'ok', ''),
     ('802.11ax (HE)', 'axbe', 'ok', ''),
     ('6 ГГц', 'ax210', 'ok', 'на BE200'),
     ('802.11be (EHT), 320 MHz', 'be', 'ok', 'проверено на BE200'),
     ('Multi-link (MLO / eMLSR)',
      'be',
      'dev',
      'выбор каналов прошивкой и eMLSR реализованы; проверка на оборудовании ожидается'),
     ('Сон и пробуждение, восстановление после ошибок прошивки', 'all', 'ok', ''),
     ('AirDrop / AWDL',
      'awdl',
      'dev',
      'на BE200/macOS 26.7 наблюдались штатный кеш узлов и двустороннее предварительное сопряжение; список '
      'AirDrop остаётся пустым'),
     ('Instant Hotspot (iPhone в меню Wi-Fi)', 'all', 'dev', '')],
    cards_h2='Поддерживаемые карты',
    th_cards=['Поколение', 'Карты', 'PCI-идентификаторы (`8086:xxxx`)', 'HAL / прошивка'],
    see_plist='см. [Info.plist](plist)',
    cards_p='Прошивка каждой карты встроена в кекст. Для семейства BE прошивку выбирает ревизия оборудования, и сначала пробуется самая высокая из адаптированных версий API. Пока не поддерживается: поколение «SC» Wi-Fi 7 (BE211/BE213, `6E70` `D240` `D340` `E340` `E440` `9327`), которому нужна прошивка, не входящая в этот проект.',
    install_h2='Установка',
    steps=['Скачайте в [Releases](releases) пакет для вашей macOS: `Tahoe-26.0-26.3` / `Tahoe-26.4-and-later` для '
     'macOS 26, `Sequoia-15.2-15.3` / `Sequoia-15.4-and-later` для macOS 15.2 и новее, `Sonoma-14.0-14.3` / '
     '`Sonoma-14.4-and-later` для macOS 14, `GoldenGate-27` для macOS 27. **Release** — для повседневной работы; '
     '**Debug** сохраняет диагностические журналы, нужные для отчёта.',
     'Положите кекст в `EFI/OC/Kexts/` и добавьте его в `Kernel → Add`. Загружайте только один кекст Wi-Fi '
     'от Intel при каждом запуске. Если одна конфигурация загружает обе системы, ограничьте каждый кекст '
     'своей системой: Tahoe 26.0–26.3.x (`25.0.0`–`25.3.99`), Tahoe 26.4–26.x (`25.4.0`–`25.99.99`), '
     'Sequoia 15.2–15.3.x (`24.2.0`–`24.3.99`), Sequoia 15.4–15.x (`24.4.0`–`24.99.99`), Sonoma 14.0–14.3 '
     '(`23.0.0`–`23.3.99`), Sonoma 14.4–14.x (`23.4.0`–`23.99.99`), Golden Gate `27.0.0`–`27.99.99`.',
     'Не сочетайте его с root-патчами «Modern Wireless» из OpenCore Legacy Patcher и любой заменой IO80211 '
     '/ Skywalk: этот драйвер использует собственный стек Wi-Fi системы.',
     'Сохраните загрузочную копию своего EFI и сначала проверьте всё с USB-накопителя.'],
    boot_h3='Аргументы загрузки',
    th_boot=['Аргумент', 'Действие'],
    boot=['Включить экспериментальный AWDL, включая llw0, и путь прошивки адаптера, включая постоянный GO на MLD.',
     'Запросить местный двухбуквенный код страны. Ограничения прошивки продолжают действовать.',
     'Отключить HE/EHT для целей WCL; по умолчанию включён при поддержке прошивкой.',
     'Выбирать WPA2-Personal в совместимых переходных сетях WPA2/WPA3. По умолчанию выключено; исключены 6 '
     'ГГц и MLO.',
     'Включить подробный журнал драйвера. В Debug он уже включён.'],
    cont_h2='Continuity',
    hot_h3='Instant Hotspot',
    hot_p='Instant Hotspot использует обнаружение и активацию по Bluetooth, направленное сканирование Wi-Fi и штатную аутентификацию. BE200 под macOS 26.7 подключался к точке доступа iPhone. Автоматическое обнаружение, повторное подключение и длительная работа ещё проверяются.',
    awdl_h3='AirDrop (AWDL)',
    awdl_p='`awdl0` создаётся, и им управляет собственный стек AWDL macOS. Для AirDrop карта должна слушать канал AWDL, оставаясь в вашей сети. У всех карт Intel, кроме AX411, один радиомодуль (eMLSR в Wi-Fi 7 — тоже один радиомодуль), поэтому прошивка делит время между ними:',
    awdl_li=['**Карты AX** (прошивка без MLD): постоянный слушатель с собственным контекстом канала — та же '
     'конструкция, которую [ForbiddenItlwm](forbidden) запускает на AX211, с AirDrop в обе стороны.',
     '**Карты BE** (прошивка MLD) используют постоянный P2P GO с отдельными очередями управления, multicast '
     'и данных узлов. Сканирование на переднем плане освобождает контекст GO, фоновое сканирование других '
     'каналов делает это по необходимости. Окна AWDL резервируют время основному каналу Wi-Fi. Работа без '
     'подключения Wi-Fi и длительная передача AirDrop ещё проверяются.',
     '**Карты iwm** (серии 7000, 8000 и 9000): постоянный приём запускается после подключения к Wi-Fi. '
     'Новые модели ещё предстоит проверить на реальном оборудовании.',
     '**Карты iwn с PAN и P2P** (сначала 6205 и 6235): подключитесь к Wi-Fi на канале 6 и загрузитесь с '
     '`-itlawdl`. Работу AirDrop на этом канале ещё предстоит проверить на реальном оборудовании.'],
    awdl_p2='AirDrop требует работающих BLE-рекламы и сканирования. [Eric-BlueToolFixup](bt_releases) предоставляет дополнительные исправления Intel BLE отдельным выпуском. AWDL использует штатный кеш узлов и проверку структуры интерфейсов macOS. Обнаружение, расписание окон и передача данных остаются экспериментальными.',
    rep_h2='Сообщить о проблеме',
    rep_p='Перед воспроизведением запустите `Collect-EricWirelessDiagnostics.command` из пакета Debug. Укажите адаптер, второе устройство и результат в [issue на GitHub](issues). ZIP с сетевыми данными отправьте приватно.',
    rep_btn='Создать issue',
    build_h2='Сборка', copy='Копировать', copied='Скопировано',
    build_p='Для сборки нужны Xcode и указанная версия MacKernelSDK. Цель Golden Gate может включать доступный только для чтения слой совместимости 802.1X, дополняющий отсутствующие в macOS 27 пользовательские компоненты; закреплённые входные данные и команду сборки см. в [GoldenGate.md](goldengate). [BE200.md](be200md) описывает прошивки, каналы MLD и совместную работу AWDL. [WPA3-Enterprise.md](enterprise) содержит режимы аутентификации, шифры, передачу PMK и аппаратные ограничения.',
    lic_h2='Лицензия',
    lic_p='GPL-2.0, унаследована от itlwm. Прошивка Intel распространяется по собственной лицензии: см. [лицензию на прошивки Intel](fwlicense). Полный текст: [LICENSE](license).',
    foot=['Репозиторий', 'Releases', 'Issues'],
)
