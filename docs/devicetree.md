# SoC 与处理器设备树

## 层次与启动流程

`soc/qemu/virt.h`、`soc/rockchip/rk3568.h` 只存放进入 C 之前所需的
MMIO 地址、镜像偏移和平台识别常量。`soc/core.c` 在设备树解析后，根据
根节点 `compatible` 校验目标平台；不能把 RK3568 的 DTB 交给 QEMU 内核，
或者反过来用 QEMU 的外设布局启动 RK3568。

启动顺序为：早期串口 → DT 解析 → SoC/CPU 校验 → 内存初始化 →
GIC → 串口中断 → DT 定时器 → CPU 描述符 → PSCI 从核启动。

SoC `.dtsi` 描述处理器和片上固定资源，板级 `.dts` 描述 RAM、控制台、
引脚/固件约束。RK3568 的外设位于带空 `ranges` 的 `/soc` simple-bus 下，
CPU、PSCI 和架构定时器仍为根节点下的架构资源。

## CPU 属性

`kernel/cpu_topology.c` 解析 `/cpus/cpu@...` 和可选的 `/cpus/cpu-map`：

- CPU 的 `reg` 保存完整 MPIDR，而不是把低 8 位当逻辑 CPU 编号。
  RK3568 使用 `0`, `0x100`, `0x200`, `0x300`。
- 保存 `compatible`、`enable-method`、`cpu-release-addr`，以及可选的
  32/64 位 `clock-frequency` 和 `capacity-dmips-mhz`。
- 通过 `cpu` phandle 解析 socket、cluster、core、thread，支持嵌套 cluster。
  `cluster_id` 是本次设备树遍历得到的全局 cluster 编号，不一定等于节点名称后缀。
- 没有 `cpu-map` 时不根据 MPIDR 猜测物理拓扑，相关 ID 为 `-1`；
  逻辑 CPU 仍可以通过完整 MPIDR 正常启动。
- 禁用的 CPU 仍保留描述，但不加入 possible/online 集合；当前最多支持
  8 个 CPU 描述和 4 个启用 CPU。拒绝重复 MPIDR、无效 phandle、重复映射、
  不完整映射、非法 MPIDR 位或不支持的拓扑分支。
- 拓扑和频率元数据传入 `cpu_desc_t`；目前调度器不使用 capacity 进行异构
  负载均衡，也不包含 CPU DVFS。不要为了填字段而编造 CPU 工作频率。

RK3568 的 CPU 节点以 label 连接到 `cpu-map`；PMU 描述包含 SPI 228–231
及每核 `interrupt-affinity`。PMU 节点只描述硬件资源，尚无性能计数器驱动，
不会因为存在该节点就自动开启 PMU 中断。

## 启动控制台

DT 解析完成后，`xos_dtb_resolve_stdout()` 解析 `/chosen/stdout-path`，
支持绝对节点路径，以及 `/aliases` 中的别名，例如 `serial0:115200n8`。
路径后的冒号选项不参与节点匹配；当前不会据此重新设置波特率或线格式。
只有缺少 `stdout-path` 时才回退查找当前平台的固定 UART；属性存在但为空、
字符串未终止、别名不存在、目标不存在或被禁用时均停止启动，避免默默选错端口。

串口驱动校验该节点的 `compatible`、固定 MMIO 基址、最小寄存器窗口、
设备映射边界和高电平触发的 GIC SPI。可选 `reg-shift`、`reg-io-width`
必须分别匹配平台支持的布局：PL011 为 0/4，RK3568 DW APB UART 为 2/4；
省略时沿用平台的固定访问布局，不进行自动探测。
平台总线复用串口驱动已验证的节点，不再独立搜索另一份串口资源。
成功后打印 `[uart] console <节点路径> IRQ=<中断号>`。

早期串口仍在 DT 解析前使用平台固定地址。即使 `stdout-path` 指向合法的
其他 UART，目前也不支持切换端口、MMIO 地址翻译、CRU/pinctrl 配置或自动
改波特率；错误会经早期串口报告。RK3568 模板的 `serial0` 必须指向 UART2，
固件仍需完成时钟、引脚和串口线配置。

原始属性查询 `xos_dtb_get_property()` 返回 DTB 内的只读视图，长度为原始
字节数，不依赖兼容串等固定大小缓存；节点属性扫描与字符串表均检查边界。
这些指针与 DTB 同寿命，DTB 内存继续由保留区保护，调用者不能写入或释放。

## 定时器

架构定时器优先按 `interrupt-names = "...", "phys", ...` 找到非安全物理
定时器；无名称时兼容传统的第二个 `interrupts` 条目。要求它为 GIC PPI、
高电平触发。IRQ 不再写死为 30。

频率读取 `CNTFRQ_EL0`，每次中断重装 `frequency / XOS_HZ`，当前
`XOS_HZ = 100`；秒与调度 tick 的转换不再错误地使用硬件计数周期。
从核初始化会独立设置 TVAL、解除本核 PPI 屏蔽、检查频率一致性。
物理定时器和超时轮询统一使用物理计数器 `CNTPCT_EL0`。

DT 的 `clock-frequency` 仅作为固件错误的兼容覆盖值；正常固件应在各核
正确设置 CNTFRQ，不应把 QEMU 的 62.5 MHz 写进 RK3568 设备树。

## 镜像地址

QEMU 平台使用 `SOC_IMAGE_OFFSET = 0x200000`，物理装载地址为
`0x40200000`，给 QEMU 原生 Image 引导代码留出底部空间。RK3568 仍使用
`0x40000000`，偏移为 0，要求 U-Boot 在该处加载并保持地址。
同一份平台配置用于入口校验、Image 启动头和生成的链接脚本，避免三者不一致。
内核仍是固定链接镜像，不支持任意物理地址重定位。

## 验证

```sh
make test-unit
make test
make PLATFORM=rk3568 -j4
```

`make test-unit` 在主机上运行真实 CPU 拓扑解析代码，包含 RK3568 的稀疏
MPIDR、CPU 属性、禁用状态、socket/嵌套 cluster/thread 和错误数据。

`make test` 用 `CONFIG_SMP_TEST` 构建独立的 `output/qemu-virt/selftest/`
镜像，通过 QMP 读取内核真实状态，不依靠可能交错的多核打印来判断成功。
每个成功用例检查：CPU 数量、所有核的 worker/IPI 位图、每核定时器中断、
持续增长的系统 tick，以及通过虚拟串口输入 `pwd` 后返回 `/`。

启动矩阵包含 1/2/4 核、EL2→EL1、原生裸 Image、禁用 CPU、无 cpu-map、
具名定时器 IRQ、控制台别名/冒号选项和无 stdout 属性的回退；还验证错误
SoC、重复 MPIDR、失效 CPU 引用、错误定时器 IRQ，以及错误控制台路径、
失效/非法别名、未终止字符串、禁用 UART、错误寄存器宽度/间隔/窗口与 IRQ 触发类型。
日志在 `output/qemu-virt/selftest/test-*.log`，QEMU 错误在对应 `.stderr`。
脚本需要 Python 3.9+、QEMU、`fdtput`、交叉工具链的 `nm`，以及本机 Unix
socket 权限；不会使用网络端口，也不会操作开发板或磁盘设备。

设备树节点池超过当前限制会明确报错，不会悄悄丢弃后续硬件节点。
内存发现支持多个根直属 memory 节点及单节点多组 `reg`，统一排序合并后扣除
内核、DTB 与固件保留区。回归包含 bank 间空洞、多于四个元组、乱序、重叠、禁用节点
和第二个 bank 内的保留区，并验证残缺/溢出/零长度/超容量数据会阻止启动。

例如根节点使用 `#address-cells = <2>`、`#size-cells = <2>` 时，可用下面的节点
声明两段 RAM；`0x50000000..0x54000000` 的空洞不会进入页分配器：

```dts
memory@40000000 {
    device_type = "memory";
    reg = <0x0 0x40000000 0x0 0x10000000>,
          <0x0 0x54000000 0x0 0x2c000000>;
};
```

也可以拆成两个根直属 memory 节点。启动日志的 `memblock bank[]` 展示实际 RAM
并集，`memblock available[]` 展示扣除保留区后的范围，`sparse sections=` 展示最终
分段描述符数量。管理起点仍取平台 `SOC_PHYS_MEM_BASE`，运行时容量由设备树决定，
排他上限受 `LINEAR_PHYS_LIMIT` 约束；`SOC_PHYS_MEM_SIZE` 不再截断运行时容量。
QEMU 额外使用 512 MiB 和 6 GiB RAM 启动，6 GiB 用例在高于 4 GiB 的用户物理页上
执行完整应用回归；启动镜像及 DTB 仍须放在早期映射能覆盖的位置。
描述符存储支持跨多个 RAM 段预留；`sparse metadata_regions=` 记录实际存储段数。
`descriptors=` 统计全部实际 RAM 页，包含启动内核、DTB、静态保留区以及元数据页；
`sparse ram_sections=` 和 `reserved_pages=` 分别统计完整 RAM 目录项和保留页数。
保留 RAM 可用 `xos_pfn_to_page()` 查询，仍禁止进入伙伴系统；描述符存在不会新增
保留页内容的映射。物理空洞及非 RAM 的设备资源没有描述符。
碎片 RAM 回归要求不存在足够大的单段存储，同时验证多段映射后可耗尽并归还全部页。
完整厂商 Linux DTB 可能包含更多节点和未实现的 clock/reset/power provider，
不能因此认为已受支持。实板仍须按 `docs/rk3568.md` 验证。
