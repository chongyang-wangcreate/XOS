# ELF 应用程序与 exec

## 运行示例

```sh
make -j4
make run
```

进入 XOS shell 后：

```text
/bin/hello.elf hello world
hello.elf hello world
hello.elf 'quoted argument' | cat.elf
cd /bin
./hello.elf argument
./probe.elf
./probe.elf limits
./fdprobe.elf
```

输入非内置命令，shell 会 fork 子进程，调用 `execvp`，等待退出后返回提示符。
内置命令优先；含 `/` 的名称直接按绝对路径或当前目录相对路径执行，没有 `/` 的
名称按 `PATH` 逐项搜索。默认环境为 `PATH=/bin:/usr/bin`，不会自动搜索当前目录，
本地程序请使用 `./hello.elf`。不自动补 `.elf` 后缀，文件也不必有这个扩展名。
普通命令、管道、重定向和 `exec` 内建使用相同的搜索规则。
支持单引号、双引号、反斜杠转义以及管道和重定向，详见后文。
shell 整行最多接受 9 个 token（包含程序名与操作符），过量输入会报错，
而不是传递未终止的 argv 数组。

`exec hello.elf argument` 或 `exec /bin/hello.elf argument` 则替换当前 shell。应用退出后
由 init 回收进程并重新启动 shell。`exec` 失败会报告负错误码，原 shell
仍然可以继续运行。保留原有 `exec builtin`、`exec /builtin`、`exec /shell`
内置镜像入口。

用户 libc 提供 `execv`、`execvp`、`execvpe`，沿用 XOS 返回负错误码的约定：

- `execve(path, argv, envp)` 直接执行路径，显式传递环境。
- `execv(path, argv)` 直接执行路径，传递当前 `environ`。
- `execvp(file, argv)` 用当前 `environ` 中的 PATH 搜索，并传递该环境。
- `execvpe(file, argv, envp)` 使用显式 `envp` 中的 PATH 搜索，并传递该环境。

没有 PATH 时使用 `/bin:/usr/bin`；`PATH=` 和冒号之间的空分量表示当前目录，
相对目录分量相对于工作目录。搜索保持原始 `argv[0]`。某个候选不存在、前缀不是
目录或执行权限不足时尝试下一项；全部失败时优先报告权限拒绝。超长候选跳过，
仅有超长候选或其他候选也未找到时返回 ENAMETOOLONG；权限拒绝仍优先。
非法 ELF 和资源错误立即停止，不尝试将文本交给脚本解释器。
这不是完整的 POSIX/GNU libc 兼容层，尚无 `export`、`setenv` 或脚本执行支持；
独立应用的最小 `apps/runtime.c` 仍使用显式 `app_exec`，不自动导入这套 libc。

Shell 将启动错误写到 fd 2，附带负错误码和常见原因；找不到命令时子进程退出码为
127，权限拒绝或非法 ELF 等启动失败为 126。`exec` 内建失败时报告错误并保留原 Shell。
`2>` 可以捕获这些错误信息，父 Shell 的退出状态提示仍写到其标准输出。

## 独立应用构建

```sh
make apps
make PLATFORM=rk3568 apps
```

产物为 `output/<平台>/apps/` 中的 `hello.elf`、`probe.elf`、`fdprobe.elf`、
`cat.elf` 和 `ioprobe.elf`，它们是单独链接的
AArch64 ELF 文件，不是内核用户代码段的入口别名。
`apps/app.lds` 定义 `0x400000` 的固定虚拟链接地址，代码/只读数据与可写
数据/BSS 使用不重叠的 `PT_LOAD` 页。`apps/start.S` 从初始栈取得参数，
调用 `main`，再通过 XOS exit 系统调用退出。

`apps/runtime.c` 提供最小的 XOS 系统调用封装和标准输出（fd 1），不依赖宿主机
libc，也不直接访问某块开发板的 UART 寄存器。XOS 的系统调用编号与 Linux
不同，不能把任意 Linux 用户程序复制进来就运行。

构建时将这些完整 ELF 文件作为只读数据打包进镜像；启动时
`fs/boot_apps.c` 在根文件系统安装这五个 `/bin/*.elf` 和
用于错误格式测试的 `/bin/not-elf.txt`。该文本文件的内容是
`This is not an ELF executable.`，所以 `cat /bin/not-elf.txt` 输出这句话是
正常读取，不是报错；直接执行该文件才会返回 `exec failed: ... (-8)`。
执行时仍通过 VFS 打开文件、读取
ELF 头和程序段、分配新地址空间，并非直接调用内核内置函数。这样无需磁盘
镜像或下载工具即可验证完整执行链路。嵌入文件本身不可写。

ELF 加载器还可通过已有 ext4、tmpfs 文件操作读取程序。
内核读取使用独立 `read_kernel` 操作，不把内核缓冲区伪装成用户地址，也不
放宽 `copy_to_user` 的地址检查。向外部存储部署文件、板级存储驱动及挂载
仍依赖已有 VFS/设备能力；本次不新增上传命令或 RK3568 存储驱动。

## 加载和交接

- 支持 ELF64、小端、AArch64、静态 `ET_EXEC`。校验程序头表和文件范围、
  地址/长度溢出、段对齐、段页重叠、入口必须位于有文件内容的可执行段。
- 当前允许的映像虚拟地址为 `0x10000..0xffffffff`，映像跨度不超过 16 MiB，
  程序头最多 128 个。拒绝 PIE、动态链接/解释器、TLS、可执行栈及 W+X 段。
  不支持多个 LOAD 段共享同一页，即使该 ELF 在其他系统上合法。
- 程序页逐页分配，文件内容装入后其余内存清零，包括跨页 BSS。
  代码页只读可执行，数据页、栈和堆不可执行。完成必要的缓存维护再跳转。
- 新页表、程序段和参数栈全部准备成功后才切换地址空间；失败释放新资源，
  不销毁原程序。成功后释放旧地址空间，保留 PID、工作目录和未标记
  close-on-exec 的已打开文件。
- 每个 argv/envp 向量最多 16 个字符串，每个字符串最多 255 字节，不含
  结尾 NUL；支持空字符串。过量返回 `-E2BIG`，无效用户地址返回 `-EFAULT`。
- 初始 SP 为 16 字节对齐，内容依次为 argc、argv、NULL、envp、NULL、auxv；
  auxv 当前包含 `AT_PAGESZ`、`AT_ENTRY`、`AT_NULL`。x0/x1/x2 同时传递
  argc/argv/envp。这里只提供自带运行时需要的最小 ABI，不是完整 Linux ABI。
- 栈保留现有 8 MiB 虚拟范围，按需分配；堆保留映像末尾后的 256 MiB
  虚拟范围，不在 exec 时一次申请全部物理页。尚未提供完整 libc/动态加载器。

## 验证

```sh
make test-unit
make test
make PLATFORM=rk3568 -j4
```

主机单测直接链接真实 ELF 校验代码，覆盖正常布局和各类错误头/段。
`tests/exec_test.c` 模拟 execve 系统调用，校验搜索顺序、原 argv/envp 传递、
默认/空/相对 PATH、错误优先级与候选路径长度边界。
QEMU 在单核、四核下验证绝对/相对路径执行、重复 fork/exec/wait、
初始化数据和跨页 BSS、argv/envp 与空字符串、超过一页的最大参数栈、
参数限制、非法指针、失败后继续运行，以及 exec 替换 shell。
还验证 `close`、`dup2`、共享文件偏移、描述符耗尽/回收、fork 的关闭隔离，
以及 exec 成功关闭 `O_CLOEXEC` 描述符、失败保持原状态。
PATH 回归覆盖普通名称、后续目录、无权限候选后继续搜索、非法 ELF 立即停止、
默认不搜索当前目录、管道/重定向、fd 2 错误捕获，以及 `exec` 按名称替换 Shell。
日志为 `output/qemu-virt/selftest/test-exec-1cpu.log` 和 `test-exec-4cpu.log`。
RK3568 当前仅验证交叉构建，尚无实板运行结果。

## waitpid 与退出回收

`waitpid(pid, status, options)` 沿用系统调用编号 16，成功返回回收的子进程 PID。
`pid > 0` 等待指定子进程，`pid == -1` 等待任意子进程；目前不支持进程组选择。
`options == 1` 表示 WNOHANG：有匹配子进程但尚未可回收时返回 0，不写 status。
无匹配子进程返回 ECHILD；不支持的 pid 或选项返回 EINVAL。

status 可为 NULL，表示忽略退出码。非空时通过 `copy_to_user` 写入一个 int，
检查写权限、映射范围并处理 COW。写入失败返回 EFAULT，释放本次回收占用，
保留子进程的僵尸状态、PID 和退出码；之后可用有效地址再次 waitpid。
只有成功复制退出码（或 status 为 NULL）才真正释放子进程资源。
无可回收子进程时不会提前访问 status；退出码当前为原始 int，不是 POSIX
编码等待状态，也尚未支持信号中断等待。阻塞等待在任务锁下检查并占用可回收
子进程；没有退出结果时登记目标 PID、挂起父进程并移出运行队列，不注册 tick
轮询定时器。子进程退出并完成 CPU 切换后，通知等待它或任意子进程的父进程。
检查条件与登记等待使用同一把锁，避免子进程恰在两者之间退出导致漏唤醒。
内核 init 及内核进程自测使用独立的 `xos_waitpid` 内部接口接收内核地址；
用户系统调用只走受检查的 `do_sys_waitpid`，不会因复制失败而退回直接写入。

`/bin/ioprobe.elf wait` 使用 pipe 控制子进程退出时机，覆盖 WNOHANG 不修改
输出、非法选项、坏地址/只读地址/跨映射边界、失败重试、任意子进程等待、
NULL 输出、COW 写入和重复回收返回 ECHILD；还覆盖指定子进程与兄弟进程
交错退出、四个子进程的任意顺序回收及反复 fork/exit/wait，纳入单核及四核
QEMU 回归。事件等待成功标记为 `[io-probe] wait-event+specific+any+sibling-race=ok`。

## 文件描述符

用户 libc 新增 `close(fd)` 与 `dup2(oldfd, newfd)`，系统调用编号追加在原有
编号之后，不改变现有 ELF 的调用编号。独立应用的最小运行时可通过
`app_syscall(19, fd, 0, 0)`、`app_syscall(20, oldfd, newfd, 0)` 使用它们。

- `close` 解除当前进程的描述符引用，最后一个引用关闭时才释放文件对象。
  其他 dup/fork 引用仍可访问文件；无效或重复关闭返回 `-EBADF`。
- `dup` 返回最低可用描述符；`dup2` 在文件表锁内替换目标，关闭旧目标引用，
  两者均共享打开文件对象和偏移。`dup2(fd, fd)` 验证描述符后原样返回。
- 描述符表当前最多 1024 项，耗尽返回 `-EMFILE`，不会再用负索引写位图。
- `O_CLOEXEC` 存在每个描述符自己的位图中，而非把共享文件对象的标志当作
  关闭依据。fork 复制该位图；dup/dup2 创建的新引用清除此标志，
  `dup2(fd, fd)` 不清除。关闭并复用描述符也不会继承旧标志。
- 只有 exec 已成功提交新镜像时才关闭这些描述符；加载失败不关闭。
  可通过下面的 `fcntl` 接口修改关闭标志；当前没有 `dup3`。

### 挂载信息查看

Shell 的 `mount` 当前是只读查询命令，不接受文件系统类型、设备或目标路径参数。
例如启动后的挂载表包含：

```text
none on / type rootfs (rw)
/dev on /dev type devfs (rw)
/tmp on /tmp type tmpfs (rw)
```

顺序按挂载树先序遍历，不保证按路径排序。`source` 显示挂载时保存的来源名称，
`none` 表示没有设置来源；`/tmp`、`/dev` 不代表物理块设备。
输出使用 fd 1，支持 `mount > /test/mounts` 或 `mount | ./cat.elf`；参数错误返回状态 2。

libc 提供 XOS 专用接口 `int getmountinfo(unsigned int index, struct xos_mount_info *info)`，
使用新增系统调用 44，不改变旧编号。结构定义在 `include/fsh/xos_mount.h`：
包含 512 字节目标路径、128 字节来源、32 字节文件系统类型和 32 位标志，总大小 676 字节。

- 索引从 0 开始，成功返回 1；到达末尾返回 0 且不修改输出记录；失败返回负错误码。
  当前索引上限为 `XOS_MOUNT_LIMIT=256`，越界或底层调用的结构大小不匹配返回 `-EINVAL`。
- 所有返回字符串以 NUL 结束，过长返回 `-ENAMETOOLONG`，不悄悄截断；不暴露内核指针。
  来源、目标和类型字符串分别有固定长度，不通过文本分隔符在内核与用户间传递。
- 查询不要求 root；记录复制支持 COW，坏地址或只读输出返回 `-EFAULT`。
  NULL 输出总是报错；到达末尾时不访问其他非 NULL 输出地址。
- 先在文件系统锁和挂载锁下构建一条记录，再解锁访问用户内存。索引不是稳定 ID，
  多次调用不是整个挂载表的原子快照；当前没有用户态挂载/卸载接口或独立挂载命名空间。
- 路径跨挂载点只切换当前路径，不修改挂载缓存占用标记。本轮修正历史代码把
  `alloc_count` 当引用计数递减的问题，防止启动时后续挂载复用仍在使用的根挂载槽位；
  枚举遇到异常占用状态返回 `-EIO`，挂载跟随也按实际跨越次数执行循环上限检查。
- `ro/rw` 综合挂载只读标志和超级块只读属性；额外展示已保存的 `nosuid/nodev/noexec`
  标志，不代表本轮补齐这些标志的全部执行检查。

`/tmp` 在启动时挂载了 tmpfs，因此 `rename /tmp /tmp1` 返回 `-EBUSY`（error 16），
而 `/tmp` 内普通目录的 rename 正常。Shell 保留原始错误号，并为 `EBUSY` 显示
`device or resource busy (mounted or in-use object)`，为 `EXDEV` 显示跨文件系统移动不支持。
忙对象不一定都是挂载点，也可能是仍被使用的目录；本轮不删除挂载点保护，不实现 `umount`。

运行 `./ioprobe.elf mounts` 检查 rootfs/tmpfs/devfs、结构大小、非法输出、枚举结束、
非 root 查询、COW 及挂载点 rename 保护；单核、四核回归还验证 Shell 的重定向和管道。

### 独立偏移 I/O：pread / pwrite

系统调用编号 42、43 分别为 `pread`、`pwrite`，保留原有编号。
libc 在 `usr/stdlib.h` 声明：

```c
ssize_t pread(int fd, void *buffer, size_t count, off_t offset);
ssize_t pwrite(int fd, const void *buffer, size_t count, off_t offset);
```

- 从指定的非负字节偏移读取或写入，返回实际字节数或 XOS 负错误码。
  偏移、长度与返回值均保留 AArch64 的 64 位宽度；后续发生故障时，文件回调可返回
  已完成的部分字节数。EOF 返回 0，短传输由应用自行处理。
- 不修改打开文件的共享偏移，成功、错误、零长度调用均如此；不使用
  `lseek + read/write` 模拟，因此不会干扰 dup/fork 引用的顺序读写。
- `pwrite` 始终使用传入偏移，即使打开文件设置了 `O_APPEND`，也不追加到 EOF；
  不临时清除共享标志。普通 `write/writev` 仍遵守追加模式。
- 当前只支持普通文件：管道、控制台等返回 `-ESPIPE`，读取目录返回 `-EISDIR`。
  无效 fd、读写方向不匹配返回 `-EBADF`，包括零长度调用。
- 负偏移或长度超过 `ssize_t` 正数上限返回 `-EINVAL`；偏移加长度超出有符号
  64 位范围返回 `-EOVERFLOW`。有效普通文件的零长度调用不访问缓冲区。
- RAMFS/tmpfs 与内嵌 ELF 的用户缓冲区通过受检查的复制接口访问，支持 COW；
  文件引用固定至调用结束。ext4 本轮只修正偏移回写，原有用户缓冲区访问仍待审计，
  不将其视为已完成安全边界验证的用户 I/O 后端。
  文件数据及大小沿用普通文件全局锁保护，回调只推进局部偏移。
- RAMFS/tmpfs 保留现有稀疏文件和 32 位文件大小限制，非空写入从 `0xffffffff`
  或更大位置开始返回 `-EFBIG`；内嵌 ELF 支持定位读取，ext4 仍受其已有覆盖写限制。
  本轮不增加 `preadv/pwritev` 或大文件格式支持。

运行 `./ioprobe.elf at`，覆盖指定位置、dup/fork 共享偏移不变、追加标志、稀疏写入、
64 位边界、非法地址、权限、非定位设备、内嵌 ELF 及 unlink 后并发访问。
单核、四核自动回归均执行此探针；ext4 的变更通过构建检查，尚无磁盘镜像运行验证。

### 分散聚集 I/O：readv / writev

系统调用编号 40、41 分别为 `readv`、`writev`，原有编号不变。
libc 在 `usr/stdlib.h` 声明接口，向量结构在 `include/fsh/xos_uio.h`：

```c
struct iovec {
    void *iov_base;
    size_t iov_len;
};

ssize_t readv(int fd, const struct iovec *iov, int count);
ssize_t writev(int fd, const struct iovec *iov, int count);
```

- 按数组顺序读入或写出各段，返回实际传输的总字节数。沿用 XOS 的负错误码约定，
  不通过全局 `errno` 返回错误；短传输、EOF 或后续错误停止操作，已经成功的字节数优先返回。
- 最多 `IOV_MAX=1024` 段；负段数、超过上限、总长度超过 `ssize_t` 正数上限返回 `-EINVAL`。
  向量描述符先复制到内核，避免读入覆盖用户向量数组时改变后续操作。
- 零长度段忽略基址，零段数不访问向量地址；仍检查 fd 和读写能力。
  非空向量数据经用户内存复制接口访问，非法地址返回 `-EFAULT` 或此前完成的字节数。
- 普通文件一次持锁处理整组向量，连续推进共享偏移；`O_APPEND` 在同一临界区内
  一次定位末尾再写入全部段，避免普通文件的其他写操作插入段间。
- 管道按总长度而非每段长度判断原子性：总长不超过 512 字节时先聚合再整体入队，
  空间不足的非阻塞写返回 `-EAGAIN`，不会留下前缀；坏地址也不提交该原子块。
  大写入按 512 字节分块，可能短写或与其他写者交错，不保证整组原子性。
- 管道读取一次可用的连续环形区间并分散到各段，不为填满后续段再次阻塞。
  环形边界可能导致短读；非阻塞空管道返回 `-EAGAIN`，写端全部关闭后返回 EOF，
  无读者写入返回 `-EPIPE`，当前没有 `SIGPIPE` 信号。
- 本轮不增加 `preadv/pwritev`、异步 I/O 或零拷贝；除管道外，其他设备沿用标量读写回调。

可在 Shell 执行 `./ioprobe.elf vector`，检查文件偏移、追加、权限、非法参数、部分故障、
管道短读与非阻塞短写，以及双写者跨段 512 字节记录的原子性；自动回归在单核和四核执行。

### 多路等待 poll

系统调用编号 39 为 `poll`，原有系统调用编号不变。libc 在 `usr/stdlib.h` 提供：

```c
int poll(struct pollfd *fds, nfds_t count, int timeout);
```

结构及事件位定义在 `include/fsh/xos_poll.h`：`fd` 为描述符，`events` 为请求事件，
`revents` 为返回事件。当前支持 `POLLIN/POLLOUT/POLLERR/POLLHUP/POLLNVAL`。

- 返回有事件的数组项数量，不是事件位总数；重复 fd 按各自数组项计数。
  负 fd 被忽略且 `revents` 清零；无效非负 fd 返回 `POLLNVAL`，不使整个调用失败。
- `timeout` 单位为毫秒；0 立即查询，负数无限等待，正数等待至事件或超时。
  超时返回 0。`count=0` 可作定时等待，此时不访问 `fds`；最多支持 1024 项。
- 管道读端有缓冲数据时报告 `POLLIN`，最后一个写端关闭后报告 `POLLHUP`。
  有残留数据时可同时报告两者，数据读完后仍报告 `POLLHUP`，下一次 read 得到 EOF。
- 管道写端剩余空间至少 512 字节时报告 `POLLOUT`，不保证任意大写入不会阻塞。
  最后一个读端关闭后报告 `POLLERR`。错误、断开和无效 fd 事件不受 `events` 屏蔽。
- 普通文件始终报告请求的读写就绪（包括文件末尾），不检查 fd 的读写权限；
  真正读写仍由 read/write 检查权限。控制台支持输入队列的 `POLLIN` 和同步输出的
  `POLLOUT`；其他尚无 poll 回调的设备、目录暂返回
  `-EOPNOTSUPP`，不假装可读。未知请求事件位被忽略，不支持优先带外数据事件。
- 等待期间固定文件引用；不占用文件表锁或忙循环扫描。每个管道和控制台维护独立订阅队列，
  只唤醒该设备上关注相应事件的 poll 调用，不再全局广播；同一调用的重复 fd 只实际唤醒一次。
  驱动在设备锁内先登记订阅再查询就绪，通知与任务挂起使用同一 guard 交接，避免丢失通知。
  设备只在空转非空、写空间达到原子块阈值或端点关闭等就绪变化时通知。
  每次唤醒仍重新扫描本次调用的 fd 数组，这是电平触发等待，不保证事件发生后一直保持就绪。
  主核 tick 检查硬件计数器截止时间，通常以约 10ms 粒度唤醒，调度可能进一步延迟。
  有限等待按截止时间排序，tick 只处理队首到期项；无限等待不挂超时队列，
  `count=0` 的纯定时等待也不会被串口或管道流量提前唤醒。
  成功、超时和错误路径均先撤销订阅，再释放文件引用，避免设备持有已释放的等待节点。
  当前没有信号中断等待、`ppoll` 或 `select`；并发关闭被监视 fd 的语义不作保证。

坏用户地址返回 `-EFAULT`，超过数量上限返回 `-EINVAL`，错误沿用负错误码约定。
`/bin/ioprobe.elf poll` 覆盖多 fd、重复项、1024 项边界、超时、数据与断开唤醒、
写空间阈值及普通文件。Shell 管线暂不改用 poll，仍保持阻塞连接方式。
`/bin/ioprobe.elf queues` 验证多来源订阅、重复项、无关数据以及超时和错误后的清理。
主机单测 `tests/poll_wait_test.c` 直接计数调度唤醒，覆盖来源和事件隔离、通知交接、
重复通知合并、断开事件、截止时间排序及取消等待。

### 控制台 poll 与非阻塞输入

`/dev/console` 可通过 `open(..., O_NONBLOCK)` 或 `fcntl(fd, F_SETFL, O_NONBLOCK)`
启用非阻塞读取：没有输入时返回 `-EAGAIN`，有输入时读取一个字节；零长度 read 返回 0。
清除 `O_NONBLOCK` 恢复阻塞读取。dup/fork 共享同一打开对象的状态，独立 open 的状态互不影响，
但所有控制台打开对象消费同一个串口输入队列，不提供每进程独立终端。

- `poll(fd, POLLIN)` 在有缓冲字符时立即就绪，否则等待 UART 输入或超时；
  不要求先收到换行，也不消费字符。读空后不再报告 `POLLIN`。
- fd 0、1、2 都可参与 poll；`POLLOUT` 表示可以调用同步发送，不表示该 fd 有写权限。
  read/write 继续检查访问模式，错误描述符方向返回 `-EBADF`。
- 当前发送仍直接输出到硬件，没有异步 TX 队列；`O_NONBLOCK` 只改变输入等待行为，
  write 及 `POLLOUT` 就绪后的 write 仍可能等待 UART FIFO，不保证任意大输出不阻塞。
- 输入队列、阻塞读者、状态标志和就绪查询使用同一 IRQ-safe 锁。
  输入或状态切换会唤醒全部读者重新竞争，避免单一读者指针失效及检查到入队之间丢失通知。
  驱动的 `F_GETFL/F_SETFL` 回调不持有文件系统目录锁，不会阻塞无关文件操作。
- 环形输入缓冲区为 256 字节，预留一个槽位，有效容量 255 字节。
  队列满时 IRQ 丢弃新输入而不调度等待，保留已有输入；暂不支持硬件流控或溢出错误上报。
  当前无 termios、规范行模式、Ctrl-D EOF、信号或终端挂断事件。
- 读取前准备用户页，成功复制后才移动读游标，坏地址返回 `-EFAULT` 而不消耗输入。

`/bin/ioprobe.elf tty` 配合自动串口输入，验证标准 fd 就绪、空读与超时、dup/fork、
状态切换唤醒多个读者、坏地址保留输入、队列回绕和多个 poll 等待者的广播通知。

### 描述符控制 fcntl

系统调用编号 37 为 `fcntl`，libc 在 `usr/stdlib.h` 提供
`int fcntl(int fd, int command, ...)`，标志和命令定义在 `xos_fcntl.h`。
当前支持六个命令：

- `fcntl(fd, F_GETFD)` 查询描述符标志，返回 0 或 `FD_CLOEXEC`。
- `fcntl(fd, F_SETFD, FD_CLOEXEC)` 设置执行时关闭；传入 0 清除。
  标志只影响该描述符；fork 复制后父子独立，dup/dup2 新描述符清除此位。
  其他描述符标志位返回 `-EINVAL`，失败不修改原值。
- `fcntl(fd, F_GETFL)` 查询打开文件的标志和访问模式，不返回 `O_CLOEXEC`，
  也不返回已消费的 `O_CREAT/O_EXCL/O_TRUNC/O_NOCTTY`。
- `fcntl(fd, F_SETFL, O_APPEND)` 设置追加写，传入 0 清除。
  追加状态属于共享打开文件对象，因此 dup/fork 的引用都能看到变化，
  但同一路径独立 open 的文件对象不受影响。修改与普通文件读写共用全局锁。
  `O_RDONLY/O_WRONLY/O_RDWR` 及创建等不可变标志被忽略，不会升级已有 fd 权限。
  若 inode 限制为仅追加，写描述符不能清除追加位，返回 `-EPERM`。
- `fcntl(fd, F_DUPFD, minimum)` 返回大于等于 minimum 的最低空闲 fd，
  与源描述符共享文件对象、偏移及状态，但新 fd 的 `FD_CLOEXEC` 清零。
- `fcntl(fd, F_DUPFD_CLOEXEC, minimum)` 同样复制，并在安装 fd 的同一临界区内
  设置 `FD_CLOEXEC`，不需要复制后再调用 `F_SETFD`。命令值为 1030。
  两种复制均不会覆盖已有 fd，也不会改变源 fd 的关闭位；minimum 必须在
  `0..1023`，越界返回 `-EINVAL`，该范围及以上无空位返回 `-EMFILE`。

查询命令只需两个参数；设置和复制命令必须提供第三个 `int` 参数。
`F_SETFL` 支持管道和控制台输入的 `O_NONBLOCK`，状态在 dup/fork 的同一打开对象引用间共享，
管道读写两端独立；清除此位恢复阻塞模式，修改后唤醒等待者重新检查条件。
普通文件暂不支持用此接口启用非阻塞；异步通知、直接 I/O 和 no-atime 也未实现，
传入不支持的 `O_NONBLOCK/FASYNC/O_DIRECT/O_NOATIME` 返回 `-EOPNOTSUPP`，不部分修改状态。
无效 fd 返回 `-EBADF`；不支持的命令（包括记录锁）返回
`-EINVAL`。此接口不是完整 POSIX fcntl 实现，错误仍沿用 XOS 的负错误码约定。

`/bin/ioprobe.elf control` 在 RAMFS/tmpfs 上覆盖追加状态及实际内容、dup/fork
共享、描述符标志隔离、exec 成功关闭及失败保留、控制台/管道和错误参数；
还检查指定下界分配、跳过占用槽位、最高槽位耗尽/复用、fork 标志隔离及
管道最后一个写别名关闭后产生 EOF。exec 测试使用两种 F_DUPFD 命令安装新 fd，
验证加载失败保留与成功关闭。单核和四核启动回归均运行该测试。
libc 参数传递另由宿主机单元测试覆盖。

## 标准流、管道与重定向

内置 shell 在进入命令循环前建立 fd 0（只读控制台）、fd 1/2（可写控制台）。
fork/exec 继承这些描述符；独立应用的 `app_puts` 使用 fd 1，不再自行打开控制台。
shell 的字符输出也通过 `write(1, ...)`，不再直接写 UART。
内置 shell 镜像重新启动时会重新绑定控制台；不应使用 `exec builtin` 作为管道端点。

```sh
/bin/hello.elf demo | /bin/cat.elf
/bin/hello.elf demo > /test/out
cat /test/out
/bin/cat.elf < /test/out | /bin/cat.elf
/bin/hello.elf again >> /test/out
/bin/ioprobe.elf error 2> /test/err
cat /test/err
/bin/ioprobe.elf
```

- `pipe(int fds[2])` 返回读端和写端，系统调用编号 21；独立 ELF 可用
  `app_syscall(21, (uint64)fds, 0, 0)`。失败返回负错误码。
- `pipe2(int fds[2], int flags)` 使用新增系统调用编号 38，原有编号不变。
  支持 0、`O_CLOEXEC`、`O_NONBLOCK` 及后两者组合；两个端点与关闭位在同一文件表临界区内安装。
  `pipe2(fds, 0)` 与 pipe 等价；`O_CLOEXEC` 不改变端点读写方向，且不会作为
  `F_GETFL` 的状态返回。fork 复制关闭位，exec 成功关闭带标志的端点，失败保留。
  未知标志返回 `-EINVAL`；`O_NONBLOCK` 同时初始化两个端点的非阻塞状态。
  创建前检查完整输出缓冲区可写，坏地址返回 `-EFAULT`；只有一个可用 fd 时
  返回 `-EMFILE` 并归还已预留的槽位，不留下半对管道。失败不发布有效输出 fd，
  但用户页映射等变化不保证回滚。pipe 沿用同一创建和失败清理流程。
- 管道容量 4096 字节，空管道等待写入，满管道等待读出；单次不超过 512
  字节的写入不与其他写者交错。更大的写入可能分段或短写。
- 非阻塞空读在仍有写端时返回 `-EAGAIN`，无写端则返回 EOF。
  不超过 512 字节的非阻塞写必须有足够空间，否则返回 `-EAGAIN` 且不写入；
  更大的写入利用剩余空间并允许短写，完全无空间且未写入时返回 `-EAGAIN`。
  零长度读写返回 0；无读端写入返回 `-EPIPE`。Shell 管线仍使用阻塞模式。
  `/bin/ioprobe.elf nonblock` 覆盖容量、原子性、短写、环绕、坏地址、dup/fork 及 EOF。
- 最后一个写端关闭后，读者排空缓冲区再得到 EOF（0）；最后一个读端关闭后，
  写者得到 `-EPIPE`，已经写入部分数据时返回该字节数。尚无 SIGPIPE。
- dup/fork 共享端点引用，最后一个引用关闭才释放端点。进程在 exit 时释放文件，
  不依赖父进程 wait 才产生 EOF。管道不支持 seek（`-ESPIPE`）。
- shell 支持最多四级前台管道及 `<`、`>`、`>>`、`2>`，操作符两侧可省略空格，
  如 `cat</test/input|wc>/test/count`。仍受整行 128 字节、最多九个 token 限制。
  引号或转义中的操作符作为普通字符，不支持变量展开、后台作业、
  `2>&1` 或非阻塞 I/O。Shell 内部通过 `pipe2(O_CLOEXEC)` 建立管道，连接到
  标准输入输出时仍用 dup2 清除新标准 fd 的关闭位；多余端点及时关闭。
  带管道或重定向的内置命令在子进程执行，
  其中的 `cd` 不改变父 shell 的目录。
- rootfs 普通文件复用内存页文件操作，支持写入、读回、追加与逻辑截断；
  数据不会持久保存。截断暂保留已分配缓存页；不代表 ext4 已支持截断，
  ext4 对 `O_TRUNC` 仍返回不支持错误。

`/bin/ioprobe.elf tube` 检查 pipe2 的 flags、坏地址、端点方向及数据/EOF、
exec 成功和失败、描述符表全满或只剩一个槽位时的回滚、复用时关闭位清理，
并确认传统 pipe 兼容。纳入单核和四核 QEMU 回归；libc 参数传递另有宿主机测试。

`ioprobe.elf` 验证标准流方向、错误指针回滚、端点别名、EPIPE、20KB 阻塞传输、
环形缓冲区回绕、多写者 512 字节原子性、退出产生 EOF、文件表耗尽恢复、
跨页文件读写、截断与追加。QEMU 回归在单核、四核各重复执行，并验证真实
shell 管道、重定向、语法错误后仍能继续使用标准流。
测试失败时会在同目录保存 `.registers` 文件，便于定位多核等待/唤醒问题。

## ls 文件列表

`ls` 仍是 shell 内置命令，可直接使用，也可放进管道或重定向输出：

```text
ls
ls -la /bin
ls /bin -l
ls -A /test
ls -dF /bin
ls /bin/hello.elf /test
ls -- -filename
ls -1 /bin | /bin/cat.elf
ls -r /bin
ls -U /bin
ls /bin > /test/list 2> /test/ls-errors
```

- 默认每行一项，隐藏点开头的名称；`-1` 显式选择单行布局。
- `-a` 显示所有项；`-A` 显示隐藏项但排除 `.`、`..`。两者以最后一个为准。
- `-l` 输出类型及权限、链接数、数字 UID/GID、字节大小、名称；大小不截断为 32 位。
- `-d` 列出目录本身；`-F` 添加 `/`、`*` 等类型标记。
- 默认按名称的字节顺序排序；`-r` 逆序；`-U` 按文件系统枚举顺序流式输出，
  此时忽略 `-r`。排序最多缓存 256 项，超过时明确报错，可改用 `-U`。
- 支持组合选项、多路径、路径后的选项，`--` 后的参数一律作为路径。
- 错误写入 fd 2，包含路径和 XOS 错误码；访问错误返回 1，非法选项返回 2，
  某个路径失败不阻止处理其余路径。输出写入失败也返回非零。

目录读取使用实际返回长度校验变长记录，并在结束或出错时关闭描述符。
目前不做递归、彩色、多列或用户名/时间格式化；
符号链接解析行为沿用当前 `stat` 接口。shell 的行长及参数数量限制仍然适用。
回归覆盖隐藏项、文件/目录、多路径、错误重定向、140 次重复列目录、
80 个文件的跨缓冲区读取，以及 `stat/readdir` 的无效指针和错误描述符。

## 基础 shell 命令

这些命令作为内置命令运行，支持已有管道和重定向：

```text
help
help ls
echo hello XOS
echo -n hello > /test/message
mkdir -p /test/demo/input /test/demo/output
touch /test/demo/input/empty
cp /test/message /test/demo/output
wc /test/message
wc -lc /test/message
echo hello world | wc
wc -c < /test/message
```

- `echo [-n] [text ...]`：用空格连接参数；`-n` 省略末尾换行，不解释反斜杠转义。
- `mkdir [-p] [--] path ...`：创建多个目录；`-p` 逐级建立父目录，并接受已存在的目录。
- `touch [-c] [--] file ...`：建立缺失的普通文件，保留已有内容；`-c` 跳过不存在的路径。
  当前没有更新时间戳的系统调用，因此不会刷新已有文件的访问/修改时间。
- `cp [--] source destination`：复制单个普通文件，也支持目标目录；覆盖时截断旧内容，
  检查同 inode 防止复制到自身，并循环处理短写。失败时可能留下部分目标内容，
  不提供原子替换、递归或元数据完整保留；文件系统必须支持目标写入和截断。
  源文件属性通过打开后的 fstat 获取；目标路径检查与截断仍不是一个原子操作，
  不能把当前实现当作能防御并发目标路径替换的安全复制。
- `rm [-rfR] [--] path ...`：删除 RAMFS/tmpfs 普通文件；`-r`/`-R` 递归删除目录及
  隐藏文件，可组合为 `-rf`。`-f` 忽略不存在的路径，并允许没有路径参数，不会忽略
  只读、忙碌或其他操作错误。选项可放在路径前后或穿插使用，如 `rm /test/demo -rf`；
  先验证全部选项再删除，非法选项不会导致部分路径已被删除。
  支持多路径和 `--`，其后的参数全部按路径处理；拒绝特殊文件和符号链接。
  根目录、挂载点、末尾为 `.`/`..` 的目录路径受保护；被进程工作目录/根目录、打开
  的目录描述符或尚未关闭的已删除子文件占用时返回 EBUSY。递归先预检查，遇到受保护
  子目录不会进入或删除其内容；最多遍历 64 层目录。当前使用内核递归删除扩展，
  在命名空间锁内遍历，不依赖删除过程中会变化的 readdir 位置。
  已打开文件在删除后仍可读写，最后一个打开引用关闭时回收数据页、inode 和目录项。
  路径立即从目录中移除，同名新建文件拥有独立内容；只读文件系统返回错误。
- `wc [-lwc] [--] [file ...]`：统计换行数、ASCII 空白分隔的词数、原始字节数；
  无路径或路径为 `-` 时读取标准输入，多文件输出合计。计数跨读取块保持词状态。
- `rename [--] oldpath newpath`：将文件或目录重命名到完整目标路径，支持同一
  RAMFS/tmpfs 内跨目录移动、覆盖普通文件或替换空目录。已有目标目录不会自动
  拼接源文件名；以 `-` 开头的路径需在两个路径前加 `--`。必须恰好提供两个路径，
  参数错误返回 2，操作失败返回 1，成功返回 0；错误输出到标准错误。
- `chmod [--] octal-mode path ...`：设置文件或目录的权限位，模式范围为八进制
  `0000` 到 `7777`，例如 `chmod 640 /test/file`。必须使用数字模式，暂不支持
  `u+x`、`-R` 等选项；以 `-` 开头的路径需在模式前加 `--`。
  先检查模式和全部选项，再逐路径操作；路径失败返回 1 并继续，参数错误返回 2。
  仅 root 或文件属主可以修改；非 root 设置与自身有效组不匹配的 setgid 位时会被清除。
- `mv [-fT] [--] source ... destination`：在同一 RAMFS/tmpfs 中移动文件或目录。
  目标是已有目录时移入该目录；多源必须以目录为目标。`-T` 将目标作为完整路径，
  可替换空目录；`-f` 接受无交互覆盖，但不忽略其他错误。默认也不提示覆盖。
  选项可放在路径前后，先校验所有选项再执行；`--` 之后按路径处理。
  多源操作逐个执行，失败后继续处理其他源，整个命令不具备事务性。
- `help [command]`：从已注册命令中显示用法；`true` 返回 0，`false` 返回 1。
- `pwd` 成功返回 0；`cd directory` 在失败时输出错误并保留工作目录。

`mkdir/touch/wc` 支持多个路径，某个路径失败后继续处理其余路径。用法错误返回 2，
操作错误返回 1，诊断写入标准错误。shell 的 128 字节命令行和最多 9 个 token
限制仍适用，不支持通配符、变量展开和 `&&/||`。
`rmdir` libc/系统调用仅删除空目录（编号 23）；`rmtree` 为 XOS 递归目录删除扩展
（编号 24）。shell 提供 `rmdir [--] directory ...`，仅删除空目录，不递归，
失败时继续处理后续目录；暂不支持 `rmdir -p`。`unlink` 编号为 22，
路径上限为 511 字节；用法错误返回 2，操作错误返回 1，诊断写入标准错误。

## shell 按键与行编辑

- 使用独立的增量按键解码器，串口分多次收到转义序列也能保持解析状态。
  Delete 为 `ESC [ 3 ~`，必须收到完整序列后才向后删除；不再在 `3` 处提前
  结束解析并把 `~` 插入命令。普通 `~` 仍是文本，Backspace 支持 `0x08/0x7f`。
- 支持方向键、CSI/SS3 的 Home/End、`ESC [ 1~/4~/7~/8~`；Ctrl-A/E 移到
  行首/行尾，Ctrl-U 删除光标前文本，Ctrl-K 删除光标后文本。Ctrl-C 取消当前
  尚未执行的输入并显示新提示符，不是向前台进程投递 SIGINT。
- 未支持的完整 CSI 序列丢弃，不混入命令；长数字参数被限制，不溢出。
  128 字节行缓冲区最多存储 127 字节文本，始终保留终止符，满行时忽略额外
  可打印字符，仍可退格、Delete 或回车。输入仍按单字节 ASCII 编辑。
- 历史回显先定位到旧行末尾再擦除，避免光标处于行中时破坏提示符；切换历史
  使用独立副本，不边遍历原输入边插入。向下返回最新位置时恢复原输入草稿。
- `tests/shell_keys_test.c` 覆盖转义解析；单核/四核 QEMU 回归实际编辑、执行
  命令及删除路径，检查 Delete、退格、行首尾、历史恢复、满缓冲区和取消输入。
  原有 `rm -rf`、路径后置选项、权限/sticky、打开文件删除与目录删除回归保留。

## 用户路径与 chmod 边界

`open/chdir/stat/chmod/unlink/rmdir/rmtree/rename` 通过统一的 `copy_user_path`
逐字节复制用户路径，最多接受 511 字节加结尾 NUL；`mkdir` 保留 4095 字节加
NUL 的既有上限。检查用户映射、读取权限和地址溢出，遇到 NUL 即停止，不读取
后续未映射页。空路径返回 ENOENT，坏指针或字符串跨入未映射区域返回 EFAULT，
限长范围内没有 NUL 返回 ENAMETOOLONG。路径复制完成后才执行创建、删除等操作。
内核启动和 ELF 加载仍通过接收内核路径的内部 open 接口调用。

`chmod` 沿用系统调用编号 12，libc 声明为 `chmod(const char *path, int mode)`。
在命名空间锁下解析路径并更新权限位，保留文件类型、内容、inode 身份和已打开
描述符的偏移；不分配文件描述符。支持 RAMFS/tmpfs 普通文件和目录；其他对象须
由文件系统实现 setattr，否则返回 EOPNOTSUPP。只读文件系统返回 EROFS，
immutable/append 对象返回 EPERM。仅有效 UID 为 0 或与 inode 属主匹配时可修改，
否则返回 EPERM；非 root 不能保留不属于自身有效组的 setgid 位。尚未更新 ctime。

`/bin/ioprobe.elf access` 覆盖空/坏/内核地址、未终止字符串、映射末尾 NUL、
路径长度边界、rename 目标指针失败回滚，以及 chmod 类型/内容保留和重复调用
不泄漏 fd。所有错误码按 XOS 当前编号返回。

## shell 引号与转义

- 单引号保留内部所有字符，包括空格、反斜杠和管道符。
- 双引号保留空格及操作符；其中反斜杠可转义 `"`、`\`、`$` 和反引号，
  其他字符前的反斜杠保留。当前没有变量展开或命令替换。
- 引号外的反斜杠转义紧随的一个字符，例如 `old\ name` 是一个路径。
- 相邻片段拼成一个参数，例如 `pre' mid'"end"` 得到 `pre midend`；
  `''` 和 `""` 保留为空参数，传给内置命令或 ELF 应用。
- 重定向文件名同样支持引号，包括名称恰好为 `|`、`>` 的文件。
  `2>` 仅在未引用的 token 起始处识别为标准错误重定向；`'2'>file` 输出参数 `2`。
- 未闭合引号、行尾反斜杠和 token 过多会拒绝整行，不执行已有命令或重定向；
  暂不提供跨行续写。管道语法也在打开重定向目标之前完成检查。

```text
mkdir '/test/my dir'
echo 'hello world'>"/test/my dir/old name"
rename '/test/my dir/old name' '/test/my dir/new name'
cat</test/my\ dir/new\ name|wc
echo 'literal | > <'
```

解析结果保留 token 类型，引用后的 `|`、`2>` 等文本不会再次当作操作符。
宿主机解析器单元测试覆盖引号、空参数、转义、容量边界和操作符展开；单核及
四核 QEMU 回归覆盖带空格路径的 rename/mv、连续操作符、ELF argv 和错误不改文件。

## 文件定位与稀疏读写

用户封装 `long lseek(int fd, long offset, int whence)` 位于 `usr/stdlib.h`，
使用已有系统调用 11；`SEEK_SET`/`SEEK_CUR`/`SEEK_END` 分别为 0/1/2。
返回新偏移或负错误码，系统调用适配、分发与异常返回均保留完整 64 位结果。
定位修改打开文件的偏移：dup/fork 共享，同一路径的不同 open 相互独立。
SEEK_END 以当前文件长度为基准，定位本身不会改变长度。
负位置/非法 whence 返回 EINVAL，加法越界返回 EOVERFLOW，失败保留原位置；
无效 fd 返回 EBADF，pipe 等没有定位操作的对象返回 ESPIPE。

- RAMFS/tmpfs 允许定位到超过 EOF 的非负 64 位偏移；EOF 之后读取返回 0。
  写入产生的空洞按零读取，仅实际写入的页分配内存，内核读取路径同样读零。
- inode 文件长度仍是 32 位，最大为 `0xffffffff` 字节，并非完整的大文件支持。
  在此边界及之后非空写入返回 EFBIG，跨边界写入最多返回剩余可写字节数；
  写失败不会凭空扩大文件，部分成功会更新实际写入的位置与长度。
- `O_TRUNC` 释放旧缓存页并清空长度，其他已打开描述符保留自己的偏移；
  截断后再次稀疏写入不会读出旧文件残留。`O_APPEND` 每次写入仍从 EOF 开始，
  不会被之前的 lseek 改成普通覆盖写。
- 只读内嵌 ELF 可定位读取但不可写；ext4 定位仍限于其现有 32 位文件范围，
  块设备定位保留设备容量限制，不将 RAMFS/tmpfs 的行为扩展到所有设备。
- 当前普通文件 I/O 与定位采用粗粒度睡眠式文件系统锁，避免共享偏移竞争以及
  截断与读写并发释放缓存页；阻塞 pipe 和设备读写不持有该锁。
- 用户缓冲区复制在访问之前逐页检查映射，按需补页并处理写时复制（COW）；
  fork 后向尚未解除 COW 的缓冲区 read 不再触发未处理的 EL1 写异常。
  复制方向按 VMA 读/写权限检查，不能把只读用户页当成可写缓冲区。

在 shell 中运行 `/bin/ioprobe.elf seek`，成功输出
`[io-probe] seek+64bit+sparse+truncate+append=ok`。
覆盖 SET/CUR/END、signed-64 返回及溢出、独立/dup/fork 偏移、跨页空洞、
重复截断、追加、坏用户/只读缓冲区、父子进程 COW 缓冲区隔离、
4 GiB 大小边界与不可定位 fd。

## 按文件描述符查询属性

`usr/libc/include/stat.h` 提供 `stat(path, &metadata)` 和
`fstat(fd, &metadata)`，使用相同的 `struct stat` 布局。
`stat` 保留系统调用编号 9，`fstat` 追加为 25，不改变已有 ELF 的调用编号。
独立 ELF 可调用 `app_syscall(25, fd, (uint64)&metadata, 0)`。
成功返回 0，失败返回负错误码。

- 普通文件、目录、内嵌 ELF、字符/块设备直接查询打开对象的 inode，
  不重新解析原路径，不要求描述符具备读取内容的权限，也不改变文件偏移。
  文件增大或截断后，后续 fstat 返回新的长度。
- 文件 unlink 后，只要仍有打开引用，fstat 继续成功，`st_nlink` 为 0。
  同名新建文件拥有独立身份，旧描述符不会转而查询新文件。
- dup/fork 继承的描述符查询同一对象；关闭后查询返回 EBADF。
  空指针、越界或只读输出缓冲区返回 EFAULT。无效 fd 优先返回 EBADF，
  不修改输出缓冲区。
- 匿名 pipe 的 `st_mode` 为 FIFO 类型加 0600，`st_dev` 为合成设备号 -1，
  同一 pipe 的两个端点具有相同且稳定的 `st_ino`，不同 pipe 使用不同编号，
  不使用内核地址作为用户可见身份。编号耗尽时 pipe 创建返回 ENOSPC，不回绕复用。
  `st_size/st_blocks` 为 0，`st_blksize` 为 4096，`st_nlink` 为 1；
  size 不表示当前待读字节数，查询不消费数据、不等待 pipe 数据或对端关闭。
- pipe 的 UID/GID 和时间戳暂为 0；其他 inode 的块计数、时间戳等沿用已有
  文件系统元数据。本接口不等于已经实现多用户权限或完整的元数据维护。

运行 `/bin/ioprobe.elf fstat`，成功输出
`[io-probe] fstat+unlinked+dup+fork+pipe+faults=ok`。

## 重命名与移动

libc `rename(const char *old_path, const char *new_path)` 在 `usr/stdlib.h`
声明，系统调用编号 26；独立应用使用
`app_syscall(26, (uint64)old_path, (uint64)new_path, 0)`。
成功返回 0，失败返回负错误码。rename 的目标始终是完整新路径，与 mv 默认
向已有目录内部移动的处理不同。

shell 可直接执行 `rename [--] oldpath newpath`，通过 libc 调用上述接口。
这是 XOS 的双路径重命名命令，不提供批量字符串替换或正则表达式规则。
`help rename` 显示用法；参数个数和选项检查在重命名之前完成。

- 支持同一挂载、同一超级块中的 RAMFS/tmpfs 普通文件与目录。路径最多
  511 字节，单个名字最多 127 字节；空路径返回 ENOENT，错误用户指针返回 EFAULT。
  最后一个分量为 `.`/`..` 时返回 EINVAL，根目录与挂载点返回 EBUSY。
- 在睡眠式命名空间锁下完成校验、目标移除和源目录项迁移，其他通过该锁访问
  的路径操作不会看到替换中间状态。移动保留源 inode、打开文件身份、内容和偏移，
  更新父目录引用及目录链接计数；同一路径重命名成功且不改变内容。
- 普通文件可覆盖普通文件。被覆盖的文件若仍打开，会成为链接数为零的独立对象，
  原描述符继续访问旧内容，最后关闭时回收；新路径指向移来的源文件。
- 目录可替换空目录；非空目标返回 ENOTEMPTY，打开或用作 cwd/root 的目标目录
  返回 EBUSY，尚有未关闭孤儿子文件的目标目录同样受保护。
  移动目录到自身子树返回 EINVAL；文件覆盖目录返回 EISDIR，目录覆盖文件返回 ENOTDIR。
- 打开的源目录和其子树内工作目录允许移动。getcwd 在命名空间锁内构建路径快照，
  移动后 pwd 显示新路径，`..` 沿新父目录解析。路径快照最长 511 字节，过长返回
  ENAMETOOLONG，输出缓冲区不足返回 ERANGE；不再直接 memcpy 到用户地址。
- 尾部 `/` 要求源为目录；带 `/` 的目标须为已经存在的目录。特殊文件和最终
  符号链接暂不支持移动。内嵌 ELF 内容只读，所在 RAMFS 的名字仍可重命名。
- 跨挂载或跨超级块返回 EXDEV，mv 保留源文件，不自动 cp+rm。只读文件系统
  返回 EROFS，immutable/append 对象返回 EPERM；未实现 rename 的文件系统返回
  EOPNOTSUPP，当前没有 ext4 写入或掉电恢复保证。移动还检查两端目录的写入、搜索
  权限与 sticky 约束；跨父目录移动目录时检查被移动目录的写权限。

## 最小 UID/GID 身份

- `id` 显示数字 real/effective UID/GID，`id -u` / `id -g` 仅显示有效 ID。
  启动进程默认是 root（四项均为 0），没有用户名称解析或登录认证。
- 用户库提供 `getuid/geteuid/getgid/getegid` 和
  `setuid/setgid/seteuid/setegid`，延续本工程负 errno 返回约定。
  ID 使用现有有符号类型，支持 0 到 2147483647；负数和越界值返回 EINVAL，
  原始 64 位系统调用参数在转换前检查，避免截断后变为 root。
- 有效 UID 为 0 时，`setuid/setgid` 同时设置 real/effective/saved ID；
  `seteuid/setegid` 只修改有效 ID。非 root 只能将有效 ID 切换到对应 real
  或 saved ID，其他请求返回 EPERM 且不改变身份。先设置 GID 再永久降 UID；
  仅临时修改有效 UID 不代表永久放弃原来的 root 身份。
- fork 按值复制全部凭据，子进程修改不影响父进程；当前 exec 保持全部 ID。
  尚不解释可执行文件的 setuid/setgid 位，也不提供补充组、login。
- RAMFS/tmpfs 新建文件、目录记录创建者有效 UID/GID；父目录设置 setgid
  时继续继承目录组。基础 DAC 已接入，完整安全隔离仍依赖用户指针及设备映射审计，
  不能据此运行不可信的多用户程序。
- `./ioprobe.elf identity` 回归非法 ID、临时恢复、永久降权、提权拒绝、
  父子隔离、非 root fork、exec 身份保持与新建文件属主。

```text
rename /test/old /test/new
rename /test/source-directory /test/empty-directory
rename -- -leading-dash renamed
mv /test/old /test/new
mv /test/one /test/two /test/destination-directory
mv /test/source-directory /test/empty-directory -T
mv /test/source /test/destination -f
mv -- -leading-dash renamed
/bin/ioprobe.elf rename
```

回归成功输出 `[io-probe] rename+overwrite+cwd+cycle+race=ok`。

## 基础文件访问权限

- 按有效 UID/GID 依次选择 owner、group、other 权限，不将三类权限合并。
  尚不支持补充组、ACL；root 绕过普通读写与目录搜索检查，
  但执行普通文件仍要求至少一个执行位。
- 路径遍历逐级检查目录搜索位，包含 `.`、`..`、相对路径、挂载切换和符号链接
  的目标路径。stat 不要求最终文件可读，但不能越过不可搜索的父目录；chdir
  还要求最终目录可搜索。目录打开读取检查读权限，查询目录项的 inode 仍需搜索权限。
- open 按读写模式检查文件权限；O_TRUNC 即使搭配 O_RDONLY 也要求写权限，
  检查发生在截断前。创建要求父目录写入和搜索权限；创建模式为 0000 仍可获得
  本次打开的描述符，后续重新打开按 0000 拒绝。已打开或继承的 fd 不因 chmod、
  降权而被追溯撤销，读写继续按 fd 打开模式检查。
- mkdir、unlink、rmdir、rename 检查父目录写入和搜索权限。sticky 目录中仅
  root、目录属主或目标属主可删除/替换对应项。递归删除先检查整棵树的目录
  读写、搜索与删除权限，再执行删除，避免因后续权限不足造成部分删除。
- ELF 使用内部执行专用打开路径，要求普通文件、执行权限且挂载未设置 noexec，
  不要求读取权限，支持 `0111` 的 execute-only ELF。执行成功仍保持凭据，不解释
  setuid/setgid 文件位。路径变更和打开按现有只读标志拒绝写操作。
- 启动目录不再使用历史 0000 模式；`/test` 等基础目录使用 0755。挂载在 `/tmp`
  的 tmpfs 根仍沿用该文件系统的 0755；跨身份测试各自创建专用可写目录。
- `/bin/ioprobe.elf permissions` 在 RAMFS、tmpfs 上验证读写/搜索拒绝、组权限、
  owner 优先、零模式创建、chmod 属主与 setgid、sticky 删除/覆盖、rename 两端
  权限、递归删除预检查、execute-only ELF 及失败后的对象保留。

## 用户设备映射与异常隔离

- 内置 shell 不再创建默认 UART 用户 VMA，删除旧的固定 UART 地址和设备别名
  映射入口。root 与普通用户都不能直接访问旧别名 `0x119000000`；控制台通过
  标准 fd 与内核驱动访问，不因 root 身份自动开放 MMIO。
- 内置用户映像的初始页表按 VMA 权限建立：文本用户可执行、内核不可执行，
  rodata 只读且不可执行，data/bss/stack 不可执行。fork 保持已有页表权限。
  此处只落实现有映像权限，不新增 mmap/mprotect 或通用设备映射 API。
- page_fault 在分配页面前检查用户地址范围、VMA 和读写/执行权限；合法懒分配
  与 COW 仍可恢复。对齐等非转换/权限类 abort 不尝试重新映射后重试。
  无法恢复的 EL0 数据/取指异常结束当前进程，退出码为 139；
  其他不支持的 EL0 同步异常（例如未定义指令）退出码为 132。
  日志标记 `[user-fault]`，记录 PID、PC、地址与 ESR，不再无限返回同一条坏指令。
- 这些是当前 XOS 的直接整数退出码，不是 POSIX 编码的 wait status，也未实现
  SIGSEGV/SIGILL 的信号投递、处理函数或 core dump。异常退出沿用正常资源回收，
  包括关闭 fd、释放 cwd/root 引用、唤醒父进程和 waitpid 回收。
- `memcheck` 在内置 shell 的子进程中检查旧 MMIO 别名、空指针、只读数据、
  data/stack 禁执行与未定义指令。`/bin/ioprobe.elf isolation` 在 ELF 程序中检查
  root/非 root、fork/exec 后的非法访问、非对齐独占加载、坏指针 EFAULT、异常关闭管道产生 EOF，
  以及 waitpid 状态与只能回收一次。测试预期出现 `[user-fault]` 日志。
- 此次不意味着所有系统调用用户指针、驱动访问和映射生命周期均已完成审计。
  仍需完善复制边界、失败副作用检查和后续设备映射授权；cpio 外部根文件系统仍暂缓。

## 文件属主与组 chown/chgrp

- 新增系统调用 36：`chown(path, uid, gid)`；libc 和 shell 提供对应接口。
  UID/GID 当前为有符号 int，接受 `0..2147483647`，`-1` 表示保持原值。
  系统调用同时接受 32 位和 64 位全 1 的保持标记，拒绝其他越界值，避免截断。
- 有效 UID 为 0 可以修改任意属主和组；普通用户必须拥有该 inode，不能转让
  属主，只能保持现有组或切换到自身有效 GID。没有补充组，不以 real/saved
  GID 代替组成员资格。非属主即使请求保持不变也返回 EPERM。
- 先检查路径搜索、只读挂载、immutable/append 和权限，再在命名空间锁内
  一次更新属主与组。当前仅实现 RAMFS/tmpfs 的内存 inode 更新；其他文件系统
  返回 EOPNOTSUPP，不伪装成已落盘。ctime 更新仍待后续。
- 普通文件实际改变 UID 或 GID 时清除 setuid/setgid，目录保留 setgid/sticky；
  请求相同值不清除特殊位。此为当前 XOS 的明确策略，不代表完整 POSIX 行为。
  不改变文件内容、inode 编号或打开偏移，已有 fd 的访问能力仍保留。
- shell 支持 `chown [--] uid[:gid]|:gid path ...` 和
  `chgrp [--] gid path ...`，例如 `chown 1000:100 /test/file`。
  可处理多个路径，单个路径失败仍继续处理后续路径；语法错误在修改前拒绝。
  暂无用户名/组名数据库、递归选项、fchown/lchown 或符号链接策略选项。
- `/bin/ioprobe.elf ownership` 在 RAMFS/tmpfs 检查 root 变更、属主及非属主
  鉴权、坏指针/越界 ID 失败不修改、stat/fstat、特殊位、目录组继承和 fd 保持。
  单核/四核启动回归还覆盖命令解析、非法参数和多个路径部分失败。

## 文件创建掩码 umask

- 用户态 `open` 在 `usr/stdlib.h` 统一声明为
  `int open(const char *pathname, int flags, ...)`。不带 `O_CREAT` 时可用
  `open(path, flags)`，libc 向内核传递的 mode 固定为 0；带 `O_CREAT` 时
  必须提供第三个 `int` 类型的权限参数，例如
  `open(path, O_WRONLY | O_CREAT, 0666)`。不带 `O_CREAT` 时额外提供的 mode
  被忽略，内核的三参数 open 系统调用接口保持不变。
- 新建进程的默认掩码为 `0022`；fork 按值继承，子进程修改不影响父进程，
  exec 成功或失败均保持当前掩码。普通用户可以修改自己的掩码，不需要 root。
- 系统调用 `umask` 编号为 35，libc 提供 `mode_t umask(mode_t mask)`，返回
  旧掩码，仅保存参数的低 `0777` 位。掩码存储在进程中，不修改 UID/GID。
- 用户态 `open(O_CREAT)` 和 `mkdir` 新建对象时，普通权限为
  `requested_mode & ~umask`；掩码只清除权限，不添加执行位。已存在文件的
  open、截断、追加及 chmod 不受影响。sticky/setgid 等特殊位不被掩码清除，
  子目录仍继承父目录的 setgid 和组。未实现 ACL，不存在 ACL 覆盖掩码的路径。
- 内核引导期间显式安装的目录和内置 ELF 保留指定权限，不套用用户创建掩码。
  当前 mknod 是内核初始化入口，不新增用户态 mknod 系统调用。
- shell 内建 `umask` 显示四位八进制值；`umask 0077` 设置掩码，支持可选 `--`。
  只接受 `0000` 至 `0777` 的数字八进制模式，错误参数不改变掩码；暂不支持
  `-S`、`-p` 或符号模式。无管道和重定向时直接修改当前 shell；带管道或
  重定向时沿用现有子进程执行模型，不改变父 shell。
- `touch`、重定向以 `0666` 请求新文件权限，`mkdir` 以 `0777` 请求目录权限。
  默认掩码得到文件 `0644` / 目录 `0755`，`0077` 得到 `0600` / `0700`；
  `0000` 得到 `0666` / `0777`。cp 新建目标沿用源文件请求权限，再受掩码过滤。
- `/bin/ioprobe.elf mask` 覆盖 RAMFS/tmpfs、多组掩码、旧值和高位过滤、
  已有文件与 chmod、特殊位与父目录 setgid、fork 隔离、普通用户创建、
  exec 失败回滚与成功继承。启动回归还检查 shell 命令、非法参数和管道隔离。

## 用户缓冲区与控制台读取

- 用户复制按整个地址范围检查 VMA 权限，允许跨越连续且权限符合要求的多个
  VMA；空洞、用户地址上限外、长度溢出和权限不足返回 EFAULT。栈也必须由
  实际 VMA 授权，不再通过固定栈地址范围绕过权限检查。
- `prepare_user_write` 返回 0 或 -EFAULT，在写入前检查完整范围并逐页准备
  懒分配与 COW。当前没有 mmap/munmap 或共享地址空间线程，该预准备不是
  通用的页锁定接口，也不代替未来映射并发控制或 EL1 异常恢复机制。
- 控制台 read 在等待、取走串口字符之前准备目标页，坏指针立即失败，不等待
  输入也不吞字符。控制台仍为单字节短读，只准备实际返回的 1 字节；长度为
  0 时直接返回 0。此规则不表示所有文件或管道 read 都会在等待之前检查指针。
- `/bin/ioprobe.elf buffers` 检查跨 data/heap VMA 双向复制、管道坏缓冲区
  不消费数据、控制台坏指针、COW 与懒分配；启动回归在 ready 标记后自动
  注入 `SQL` 和回车。手动运行时，看到 `console-input-ready` 后输入相同内容。
  单核和四核 QEMU 均运行此用例。
