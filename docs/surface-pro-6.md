# Surface Pro 6 上跑 PolluxOS

Surface Pro 6（2018，型号 1796）能启动 PolluxOS 的 UEFI 镜像，但**内置无线网卡
在 FreeBSD 上没有驱动**，所以桌面 Wi-Fi 窗口显示「没有无线网卡」。这不是镜像
少装了模块，换内核配置也换不出来——这块芯片没有任何 BSD 驱动。

## 硬件实情

| 项目 | 值 |
| :--- | :--- |
| 无线芯片 | Marvell AVASTAR Wireless-AC（88W8897，PCI `11ab:2b38`） |
| Linux 驱动 | `mwifiex`（`mwifiex_pcie`） |
| FreeBSD 驱动 | **没有**。FreeBSD 的 Marvell 无线驱动只有 `mwl(4)`，对应更老的 88W8363；`mwifiex` 从未被移植 |
| 蓝牙 | 同一颗芯片的组合功能，同样没有驱动 |

用 `pciconf -lv` 能看到这块卡挂在 PCI 上，但 `sysctl net.wlan.devices` 是空的：
没有任何 net80211 驱动绑定它，`ifconfig -l` 里自然也不会出现 `wlan0`。
Wi-Fi 窗口的判断就是「有没有 `wlan*` 接口」，于是它报「没有无线网卡」。

`mwifiex` 的缺失是 FreeBSD 侧的空白，不是配置问题。想让它「有驱动」，只有三条路：
外接一块网卡、在 FreeBSD 里跑一个 Linux 虚拟机（见下），或者自己写驱动。

## 现在能用的方案

### 1. USB 无线网卡（推荐，最省事）

镜像里已经带了整套 802.11 用户态（`wpa_supplicant`/`wpa_cli`、`ifconfig` 的
802.11 支持、`/etc/rc.d/wpa_supplicant`）和 `sys/modules` 下的全部无线驱动模块，
插上就能用：

1. devmatch(8) 按 USB 设备 ID 自动 `kldload` 驱动模块；
2. `rc.d/pollux_wifi` 把第一块无线父设备（`rtwn0`、`urtwn0`……）做成 `wlan0`；
3. `rc.conf` 的 `ifconfig_wlan0="WPA SYNCDHCP"` 拉起 `wpa_supplicant`
   （`/etc/wpa_supplicant.conf` 里带控制 socket，所以桌面能改网络）并跑 DHCP；
4. 桌面 Wi-Fi 窗口就能扫描、连接、记住网络。

开机后再插也认：`/etc/devd/pollux_wifi.conf` 会在网卡 attach 时补建 `wlan0`。

**买之前认芯片**——下面这些在 FreeBSD 15 的 base 里驱动 + 固件齐全，不需要装任何包：

| 芯片 | 驱动 | 频段 |
| :--- | :--- | :--- |
| RTL8188EU / RTL8192EU / RTL8192CU | `urtwn(4)` / `rtwn_usb` | 2.4 GHz |
| RTL8812AU / RTL8821AU（含 RTL8811AU） | `rtwn_usb` + `rtl8812a`/`rtl8821a` | 2.4 + 5 GHz |

RTL8811AU（常见的小号 AC600/AC1200 双频卡）是这里面最合适的：体积小、双频、
base 直接支持。

**不要买** iwlwifi / rtw88 / rtw89 / mt76 的卡（AX200/AX210 也是 PCIe 的，这台机器
用不上）：iwlwifi 的固件从 FreeBSD 14.1 起移出了 base，rtw88/rtw89/mt76 的固件
一直只在 ports 的 `net/wifi-firmware-*` 包里，而本镜像的组装流程还没有装包这一步。

### 2. USB 有线网卡 / 手机共享网络（零配置）

- USB 转以太网（RTL8153、AX88179 之类）走 `ure(4)`/`axe(4)`；
- 安卓手机 USB 共享走 `urndis(4)`，iPhone 走 `ipheth(4)`。

这些模块都在 `sys/modules` 里，devmatch 会按需加载，网卡起来后
`ifconfig_<if>` 或 `dhclient <if>` 即可上网。Surface Pro 6 只有一个 USB-A
口，插网线时 Wi-Fi 卡得另想办法（或反过来）。

### 3. wifibox（进阶，试图救活内置卡）

[wifibox](https://github.com/pgj/freebsd-wifibox) 在 bhyve 里跑一个小型 Linux，
用 PCI passthrough 把无线卡交给 Linux 的 `mwifiex` 驱动，再把流量用 tap/NAT
交回 FreeBSD。理论上这是不用外接硬件的唯一办法，但：

- 需要 VT-d/IOMMU、`vmm`、bhyve UEFI 固件，以及自己构建 Alpine guest 镜像；
- 卡必须支持 MSI，wifibox 的兼容列表里没有 Marvell 88W8897（列的都是 Intel /
  MediaTek / Realtek / Broadcom），成不成要试；
- 它交回宿主机的是一个普通以太网口（`wifibox` 的 tap），不是 `wlan0`，
  桌面的 Wi-Fi 窗口不会认它——要接它，得改桌面或改用有线口那套。

结论：可作为实验，不建议作为日常方案。

## 验证命令

```sh
pciconf -lv | grep -i -A4 marvell   # 11ab:2b38 在这里
sysctl net.wlan.devices             # 空 = 没有驱动绑定任何无线设备
ifconfig -l                         # 没有 wlan0
```

插上 USB 无线网卡之后（无需重启）：

```sh
sysctl net.wlan.devices             # rtwn0 / urtwn0 ...
ifconfig wlan0                      # 接口在，状态 active
tail -f /var/log/messages           # 看驱动 attach 和 wpa_supplicant
```

桌面的 `Wi-Fi` 窗口此时可以扫描并连接；`wpa_cli save_config` 会把网络写进
`/etc/wpa_supplicant.conf`（`update_config=1` 已在镜像里打开），下次开机自动连。

## 装到内置 SSD

镜像的 GPT 布局（EFI FAT + UFS2 rootfs）和 U 盘启动时完全一样，dd 到哪块盘就从
哪块盘启动：

```sh
# 从 U 盘启动 PolluxOS 后，确认目标盘（内置 NVMe 是 /dev/nvme0）
gpart show nvme0
dd if=/path/to/polluxos.img of=/dev/nvme0 bs=1m conv=sync
```

注意事项：

- **整块盘被覆盖**，Windows 分区和恢复分区都会没了；
- Surface UEFI 里要关掉 Secure Boot（loader 未签名），关掉之后固件会从镜像 EFI
  分区里自带的 `EFI/BOOT/BOOTX64.EFI` 启动；
- 装到内置盘之后 Wi-Fi 的结论不变：内置 Marvell 卡依旧没有驱动，USB 网卡方案
  照样适用（这也是为什么支持要落在镜像里，而不是 U 盘上的临时改动）。

## 系统放在外置 USB SSD 上：只有一个 USB-A 怎么办

Surface Pro 6 只有一个 USB-A。系统盘占用它时，网络只能从别的口或别的方式进来：

| 方案 | 做法 | 代价 / 风险 |
| :--- | :--- | :--- |
| USB 3.0 hub | 一个口分两路：SSD 和 USB 无线网卡都挂在 hub 后面 | 几十块，最便宜；风险是 Surface UEFI 不保证能从 hub 后面的存储启动，要先试。SSD 直插、hub 只挂网卡则一定能开机，但那样 hub 仍占着口 |
| Surface Dock（一代，1661） | 走 Surface Connect：供电 + 4 个 USB-A + 千兆网口，不占 USB-A | 二手一两百；SSD 继续直插平板口，无线网卡插 dock 的 USB 口（对系统就是个普通 hub，不需要驱动），顺手还能充电 |
| 用 dock 自带网口 | dock 的网卡是 RTL8153，USB ID `045e:07c6`；FreeBSD 的 `ure(4)` 驱动表里没有这个 ID | 加两行补丁（`sys/dev/usb/usbdevs` + `if_ure.c` 的 `URE_DEV` 表）应能直接有线联网，但未在实机验证 |
| wifibox | 内置 Marvell 卡交给 bhyve 里的 Linux 驱动 | 完全不占 USB，但实验性、要自己构建 guest 镜像，且交回的是以太口而非 `wlan0` |

`045e:07c6` 同时也是微软那根“Surface USB 3.0 千兆网卡”的 ID——那根要占 USB 口，
在这个场景里没用。

