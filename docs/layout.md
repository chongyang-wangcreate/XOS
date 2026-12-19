# 工程目录

从根目录执行 `make`。构建不再复制或删除根目录 Makefile；`build_script/`
已移除。保留现有内核、内存管理和文件系统的模块边界，避免仅为重命名而改动子系统。

```text
Makefile                    构建、平台选择、DTB、QEMU/GDB 入口
arch/arm64/                 异常入口、MMU、GIC、定时器、PSCI、链接布局
  boot/dts/                 QEMU 示例、SoC .dtsi 与开发板 .dts
soc/                        SoC 识别、校验与早期启动硬件常量
  core.c                    根据根节点 compatible 识别 SoC
  qemu/virt.h
  rockchip/rk3568.h
drivers/                    设备与驱动
  base/                     设备注册与平台设备
  serial/                   控制台 UART
  block/ console/ i2c/ spi/  功能驱动
include/                    公共接口和平台配置入口
init/                       早期启动与控制台交接
kernel/                     调度、进程、中断、DT 解析、同步原语
mm/                         页表、物理页、zone、slab
fs/                         VFS、系统调用入口、具体文件系统（见 fs/README.md）
lib/                        内核基础库
usr/                        用户程序、shell、libc
docs/                       构建、目录与硬件启动文档
scripts/                    QMP 启动回归工具（不是构建包装脚本）
tests/                      CPU 拓扑、ELF 校验的主机单元测试
apps/                       独立 ELF 应用、启动代码及最小运行时
output/<platform>/          对象、依赖、ELF、Image、DTB、反汇编、符号
```

`device/uart.c` 迁入 `drivers/serial/uart.c`，设备注册代码迁入
`drivers/base/device.c`。公共设备地址兼容头位于 `include/dev_addr_def.h`。
总线和驱动注册也统一到 `drivers/base/`。原根目录 `qemu.dts` 迁入
`arch/arm64/boot/dts/qemu/virt-minimal.dts`，用于最小单核 DT 示例；
`make run` 仍使用 QEMU 根据 CPU 数量及设备参数动态生成的设备树。
`soc/` 提供早期硬件常量，并在 DT 解析后校验根节点 compatible、CPU 和
PSCI 资源。设备树描述 RAM、CPU 拓扑及设备资源，不应把板级电源、引脚等
差异写死在通用内核。解析流程与支持边界见 `docs/devicetree.md`。

`make apps` 构建独立的 AArch64 ELF；`make all` 同时将示例应用安装进启动
镜像的 `/bin`。shell 支持按 PATH 搜索 `hello.elf`、直接执行 `./hello.elf`，以及
通过 `exec hello.elf` 替换 Shell；进程语义、应用 ABI 和验证方式见
`docs/applications.md`。
后续功能的依赖顺序和多用户前置条件见 `docs/roadmap.md`。

增加开发板时，在对应架构的 `boot/dts/` 中新增 `.dts` 并包含 SoC `.dtsi`。
新增 SoC 时还需添加早期映射配置，并在 Makefile 中注册平台。
`make clean PLATFORM=<platform>` 只清理该平台；不同平台构建不复用对象。
根目录旧版构建遗留的 `kernel.elf` 等不再作为运行输入，可自行清理。

## 物理基址与地址转换

`include/address_layout.h` 是 C 和启动汇编共享的虚拟地址布局。
`LINEAR_VA_OFFSET` 表示线性映射的固定偏移，而不是 RAM 起点对应的虚拟地址：

```text
linear_va = physical_address + LINEAR_VA_OFFSET
physical_address = linear_va - LINEAR_VA_OFFSET
```

因此 PA `0x40000000` 对应 VA `0xffffff8040000000`，不是
`0xffffff8000000000`。`LINEAR_MAP_VIRT_START/END` 表示当前可管理物理范围
对应的虚拟范围，END 不包含在范围内；这不保证范围内每一页都已建立映射。

`soc/*/*.h` 中的 `SOC_PHYS_MEM_BASE/SIZE` 保留平台默认 RAM 布局含义，容量宏不再
截断运行时 RAM。实际可用容量由设备树声明决定，并扣除保留区域。当前仍保留
`SOC_PHYS_MEM_BASE` 作为管理起点，两平台均为 `0x40000000`；支持范围的排他上限
`LINEAR_PHYS_LIMIT` 由 `VA_LINEAR_END - VA_LINEAR_BASE` 推导，目前为 `0x4000000000`
（物理地址 256 GiB 边界），避免线性别名进入内核镜像区域。这个地址容量上限并不
表示启动时已映射整个范围；还需足够的描述符存储空间、启动页表和目录容量。
`SOC_KERNEL_LOAD` 仍从平台基址和镜像偏移推导；`SOC_EARLY_MAP_SIZE` 控制启动
恒等映射、镜像别名和线性别名的覆盖长度，设备树也必须位于早期可访问范围。
当前启动实现要求早期范围按 2 MiB 对齐且不跨单个 L1 表项。

### 启动内存保留区

`xos_dtb_for_each_reserved()` 统一枚举 DTB 自身、DTB 头部的保留表以及
`/reserved-memory` 下启用的直属子节点的静态 `reg` 区域。保留表必须有结束项，
地址加法不得溢出；只有 `size` 而没有 `reg` 的动态保留区仍不支持，启动时会报错。

memblock 在可管理物理范围与设备树 RAM 的交集中扣除内核和上述保留区域，
将所有剩余区间记录在 `available` 中，最多 64 段，按物理地址递增排列。
区间采用 `[base, base + size)` 边界，RAM 向内按页对齐，保留区向外按页排除。
重叠或重复保留不会重复扣减；区间数量超限时停止启动，不静默丢弃保留信息。

伙伴系统现在使用 `available` 的全部区间，而不再只使用第一段。
`usable` 仅保留旧接口的首段视图。扣除页描述符存储后，所有剩余页面按实际可用页数
划分为 DMA、内核和用户三类；三类总页数等于可用总量减去描述符预留量。
`memory_banks` 保存设备树声明且与可管理物理范围相交的实际 RAM 区间，支持根节点下
多个启用的 `device_type = "memory"` 节点以及每个节点 `reg` 中的多组地址/长度。
所有 bank 按地址排序，重叠和相邻范围合并，空洞不参与 sparse 描述符或伙伴分配。
`memory` 仅为兼容接口保留首尾跨度，可能包含空洞，不能作为分配来源。
旧的 `xos_dtb_limit_usable()` 保留单段截断语义，失败时不修改输出上界。

RAM 收集读取完整原始 `reg`，不受通用设备的 `XOS_DTB_MAX_REGS` 限制；支持地址和
长度各 1 或 2 个 cell，按大端解析。缺失/残缺属性、零长度 bank、地址溢出或区间
目录超限都会拒绝初始化，失败不提交半成品。禁用和非根直属的 memory 节点不参与
收集；所有 bank 均在可管理范围外或没有完整页面时同样拒绝。尚不管理平台基址
以下的 RAM，不支持超出线性别名容量的地址或内存热插拔。

QEMU 回归同时验证 512 MiB、默认 1 GiB 和 6 GiB RAM；6 GiB 用例要求整个用户 zone
位于 4 GiB 物理地址以上，并在其上运行 ELF、fork/exec、COW、文件读写和 Shell 回归。
启动自检检查所有可管理页可分配并归还，最高分配地址达到设备树声明的 RAM 末端。
手工启动可使用 `make run QEMU_RAM_MB=6144`；生成 DTB 和实际运行使用相同容量，
修改容量无需重编译内核。DTB 默认装载在 `0x58000000`，当前启动命令要求 RAM 覆盖
该位置，不能仅靠减小容量参数启动不包含 DTB 装载地址的配置。

### 多段伙伴分配

`mm/zone_layout.c` 负责布局规划，`mm/buddy.c` 负责空闲块分配与合并，
`mm/xos_zone.c` 负责初始化衔接。采用类似 sparse 的按区间描述符模型：完整 RAM
目录 `ram_sections` 为管理范围内每个实际 RAM 页建立唯一的 `xos_page_t`，包括内核
镜像、DTB、固件保留区和描述符存储本身；空洞和 MMIO 没有描述符。
各 zone 的 `sections` 只引用其中连续且可分配的子数组，不重复分配描述符。
这不是 Linux 固定大小 section、vmemmap 或内存热插拔实现。
`size` 表示物理跨度，`z_pfn_cnt`、`available_pages` 和 `z_vm_cnt` 表示实际可管理
页数；运行时空闲量由 `free_pages` 记录。

section 目录同时考虑可用段边界、元数据存储段边界和两个 zone 分界，启动后只读。
可用区间与元数据区间各最多 64 段，对应最多 129 个 zone section。完整 RAM
目录由 bank 边界和元数据存储边界切分，最多 127 个 section。
`xos_pfn_to_page()` 查询完整 RAM，保留页也返回描述符；`xos_zone_pfn_to_page()`
只查询对应 zone 的可分配页面，保留页返回 NULL。两者均二分查找，遇空洞返回 NULL。
`xos_page_to_pfn()` 可反查普通页和保留页，非法指针返回
`XOS_INVALID_PFN`。不能再通过 zone 起始 PFN 加整个描述符数组偏移换算地址。
旧平坦模型的布局规划、伙伴算法、字段和地址换算代码在对应文件的 `#if 0`
区块中保留作对照，不参与编译。这些区块不是独立的模型切换开关，不能只启用其中一处。

描述符数组在每个元数据物理段内紧密排列，不逐 section 页对齐。设实际 RAM 页数为 N，
描述符大小为 D，先按 `ceil(N*D/PAGE_SIZE)` 估算元数据页数；优先选择能容纳
全部描述符的连续段。如果所有单段都不足，则从多个可用段前缀
分散预留，记录在 `metadata_regions` 中，总预留字节数记录在 `metadata_bytes` 中。
每个物理段的描述符容量按 `floor(size/D)` 计算，段尾不足一个描述符的空间不用。
若总容量不足以描述全部 RAM 页面，就增加预留页重新计算，元数据自身也占描述符。
当剩余可用 RAM 无法容纳这些描述符或不足以划分三个 zone 时，拒绝启动。
预留只删除或缩短可用段，不增加可用目录项。

一个 section 的描述符存储必须完整落在同一个元数据物理段内；即使物理页面连续，
描述符存储跨段时也切出新 section。伙伴块仍不跨 section 合并。启动先映射所有
元数据物理段，再初始化描述符，空洞不会因为元数据首尾跨度被误当成 RAM 映射。
旧连续元数据 sparse 规划也在 `mm/zone_layout.c` 的 `#if 0` 中保留对照。
只描述可分配页的上一版分散元数据规划同样保留。

初始化先将所有 RAM 描述符设为 `XOS_PAGE_RESERVED`、`ZONE_RESERVED`、`order=-1`、
`ref_cnt=0`，然后只对 zone 子区间执行伙伴初始化。保留页不进入空闲链表，不能通过
`xos_free_pages()` 释放。全局查询接口在初始化全部成功后才开放。
保留页有描述符不等于建立其内容映射；`no-map`/固件保留区不会因描述符存在而新增线性
映射。当前没有保留区回收、动态解保留或热插拔接口，也未撤销既有的早期映射。

初始化按每段可用范围和绝对 PFN 对齐切出最大伙伴块。分配、拆分和合并都不能
跨越 section 边界（包括物理相邻的两个 section）；释放检查块头、阶数和引用计数，
拒绝重复释放。调用者仍须持有对应
zone 的锁，启动自检则在多核和普通分配启动前执行。

DMA/内核的新增线性映射只覆盖其实际可用区间，用户区继续通过用户页表或临时映射
访问。这不是对所有早期映射的撤销：启动时已有的 DTB 等别名不由此统一移除。
完整对齐的区域使用 2 MiB 块映射，局部范围使用页映射，避免扩大 RAM 管理范围后
耗尽启动页表池；修改活动块的属性遵循 break-before-make。

`make test-unit` 包含区间拆分、DTB 保留表格式检查及 8192 次伙伴分配/释放参考模型
检查。`make test` 在缓存和多核启动前耗尽再归还各 zone，检查分配范围、页数恢复
及最高物理地址；另外验证起点覆盖、中间重叠保留区、首段仅一页且元数据位于早期
映射之外的启动，以及动态保留区、全内存保留和地址溢出时的安全拒绝。
额外构造没有任何单段能容纳全部描述符的碎片 RAM 启动，要求实际使用多个元数据段。
主机测试覆盖孤立单页、段尾损耗追加预留、512 组随机碎片布局，以及把分散描述符
映射到主机存储后对全部 zone 运行真实伙伴分配和归还。
保留页测试独立验证 RAM 双向查询、元数据自描述、保留页误释放拒绝以及容量不足拒绝。
另以 256 组随机 bank/保留前缀组合验证完整 RAM 目录与 zone 子目录的一致性。
QEMU 的 `[RAM-TEST]` 在伙伴耗尽并归还后逐页验证普通页和保留页状态。

转换接口按映射区域区分，不能互换：

- `LINEAR_P2V/LINEAR_V2P_UL`：线性映射别名，旧 `P2V/V2P` 保留兼容。
- `KERNEL_IMAGE_P2V/KERNEL_IMAGE_V2P`：内核镜像别名，与链接脚本 VMA/LMA 对应。
- `IO_P2V`：固定偏移的 MMIO 别名，仅用于已建立这种映射的设备资源。
- 用户地址、vmalloc、fixmap：必须按实际页表映射处理，不能套用线性转换。

`make test-unit` 同时检查 QEMU 和 RK3568 配置下的转换、边界及镜像加载地址。
