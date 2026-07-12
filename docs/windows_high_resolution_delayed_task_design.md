# Windows 微秒级延迟任务改造方案

## 1. 背景

当前 `PostDelayedTask` 的 `TimeDelta` 和 `Timestamp` 可以表达微秒，但 Windows
实现最终会把剩余时间向上取整到毫秒，并通过 `MultimediaTimer`/`SetTimer`
唤醒事件循环。因此，调用者即使传入 `TimeDelta::Micros()`，Windows 路径仍只能
获得毫秒级唤醒。

Linux/libevent 和 GCD 路径已经能够向系统传递微秒或更细粒度的时间。本次改造
重点是消除 Windows 实现中的 1ms 人为取整，同时保持现有普通任务、网络事件和
停止流程不变。

## 2. 目标与非目标

### 2.1 目标

- `PostDelayedTask` 接受并保留微秒级延迟。
- Windows 支持高分辨率 waitable timer 时，所有延迟任务统一使用该 timer。
- Windows 不支持或创建失败时，自动使用现有 `MultimediaTimer`/`SetTimer`。
- 高分辨率 timer 在运行期间设置失败时，永久降级到现有实现，任务不能丢失。
- 普通任务、高频任务、socket 事件、跨线程唤醒和停止流程保持兼容。
- `io/event_loop_win.*` 与 `task_queue/task_queue_win.cc` 行为一致。

### 2.2 非目标

- 不提供硬实时保证。
- 不承诺任务在目标时间的 1us 以内开始执行。
- 不通过忙等提升精度。
- 不调用 `timeBeginPeriod(1)` 改变全局或进程 timer resolution。
- 本次不删除或重新实现 `Location`。
- 本次不增加普通/高精度两套任务 API，也不按任务动态切换 timer。

改造后的能力定义为：**支持微秒级时间输入，并在平台允许时提供亚毫秒
best-effort 唤醒；实际执行仍受硬件、系统调度和事件循环负载影响。**

## 3. 总体设计

每个 Windows `EventLoopWin` 或 `TaskQueueWin` 实例在初始化时选择一次 timer
backend：

```text
创建 Windows task queue/event loop
             |
             v
尝试创建 high-resolution waitable timer
       |                         |
     成功                       失败
       |                         |
所有延迟任务使用 waitable timer  使用现有 MultimediaTimer/SetTimer
       |
运行时设置失败
       |
永久降级，并立即用现有 timer 重新安排当前任务
```

backend 在正常运行期间不反复切换。唯一允许的状态变化是从高分辨率 backend
永久降级到 legacy backend。

```cpp
enum class TimerBackend {
  kHighResolutionWaitableTimer,
  kLegacyMultimediaTimer,
};
```

这种设计使用同一份 delayed-task 优先队列，不改变任务排序，也不存在普通任务
拖延其后高精度任务的问题。

## 4. Windows 能力探测

### 4.1 探测原则

不要只依据 Windows 版本号。初始化时直接尝试创建 timer，以实际返回结果作为
能力判断：

```cpp
CreateWaitableTimerExW(
    nullptr,
    nullptr,
    CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
    TIMER_MODIFY_STATE | SYNCHRONIZE);
```

为了兼容较旧 SDK 和运行系统，建议：

1. 从 `Kernel32.dll` 动态取得 `CreateWaitableTimerExW`；
2. 函数不存在时直接选择 legacy backend；
3. 函数存在但创建返回 `nullptr` 时选择 legacy backend；
4. 仅当返回有效 handle 时启用高分辨率 backend；
5. 能力探测只在实例初始化时执行一次。

如果构建环境已经明确要求包含该 API 的最低 Windows SDK，仍应保留运行时创建
失败的降级路径。

### 4.2 Timer 封装

新增 Windows 私有封装，例如：

```cpp
class HighResolutionWaitableTimer {
 public:
  bool TryCreate();
  bool StartOneShot(TimeDelta delay);
  void Cancel();
  void Close();
  bool IsValid() const;
  HANDLE handle() const;
};
```

职责包括：

- handle 生命周期管理；
- 微秒到 100ns 单位的安全换算；
- one-shot 设置与取消；
- 保存并输出创建或设置失败原因；
- 禁止复制，允许按需要移动。

## 5. 时间计算

任务队列继续保存单调时钟下的绝对截止时间：

```cpp
Timestamp due_time = CurrentTimestamp() + delay;
```

设置 timer 时重新计算剩余时间：

```cpp
TimeDelta remaining = due_time - CurrentTimestamp();
```

waitable timer 使用相对时间，单位为 100ns，负值表示相对时间：

```cpp
LARGE_INTEGER due;
due.QuadPart = -SafeMicrosTo100Nanoseconds(remaining);
```

换算必须满足：

- `remaining <= 0` 不设置 timer，直接唤醒或处理到期任务；
- 正数最小转换为 1，即 100ns；
- 对 `remaining.us() * 10` 做饱和或溢出检查；
- 使用相对时间，避免墙上时钟调整影响任务 deadline；
- `SetWaitableTimerEx` 的 period 和 tolerable delay 均为 0。

timer signal 只表示“需要检查任务”。任务是否真正到期仍以以下条件判断：

```cpp
task.due_time() <= CurrentTimestamp()
```

因此，即使系统提前或产生虚假唤醒，也不能提前执行任务。

## 6. 调度流程

`ScheduleNextTimer()` 只关心优先队列中最早的截止时间：

```cpp
void ScheduleNextTimer() {
  CancelArmedTimer();

  if (timer_tasks_.empty())
    return;

  TimeDelta remaining =
      timer_tasks_.top().due_time() - CurrentTimestamp();

  if (remaining <= TimeDelta::Zero()) {
    WakeUp();
    return;
  }

  if (timer_backend_ == TimerBackend::kHighResolutionWaitableTimer) {
    if (high_resolution_timer_.StartOneShot(remaining))
      return;

    PermanentlyFallbackToLegacyTimer();
  }

  StartLegacyTimer(remaining);
}
```

legacy 路径保持现有取整和降级策略：

```cpp
UINT delay_ms =
    std::max<UINT>(1, remaining.RoundUpTo(TimeDelta::Millis(1)).ms<UINT>());

if (!timer_ev_.StartOneShotTimer(delay_ms)) {
  // 保持现有 SetTimer fallback。
}
```

可以保存当前 armed deadline，避免新任务晚于当前 deadline 时无意义地取消和重设
timer。但这是不改变语义的优化，不应影响第一版正确性。

## 7. 事件循环集成

`WSAWaitForMultipleEvents` 可以等待具有 `SYNCHRONIZE` 权限的不同类型对象。
因此高分辨率 waitable timer handle 可以直接进入现有等待集合，不需要桥接线程，
也不必为了该功能更换整个等待模型。

实例根据 backend 选择一个 timer handle：

```cpp
HANDLE timer_handle =
    timer_backend_ == TimerBackend::kHighResolutionWaitableTimer
        ? high_resolution_timer_.handle()
        : *timer_ev_.event_for_wait();

std::array<HANDLE, 3> events = {
    wakeup_ev_,
    timer_handle,
    socket_ev_,
};
```

事件索引和现有处理语义保持不变：

- wakeup：处理立即任务；
- timer：按当前单调时间提取全部到期任务，然后设置下一个 timer；
- socket：处理网络事件；
- stop：优先退出，不再执行新任务。

高分辨率和 legacy timer 在同一时刻只允许一个处于 active 状态。

## 8. 运行时永久降级

即使创建成功，`SetWaitableTimerEx` 仍可能失败。失败处理顺序必须是：

1. 记录一次 warning，包括 `GetLastError()`；
2. 取消并关闭 waitable timer；
3. 将 backend 标记为 `kLegacyMultimediaTimer`；
4. 立即以当前 `remaining` 设置 legacy timer；
5. 后续不再尝试创建或设置高分辨率 timer。

永久降级避免持续失败时反复调用 API 或刷日志。降级只降低精度，不能改变任务的
截止时间、顺序或可执行性。

## 9. 两条 Windows 实现路径

工程中至少存在两条 Windows delayed-task 路径：

- `io/event_loop_win.h` / `io/event_loop_win.cc`；
- `task_queue/task_queue_win.cc`。

两者应复用同一个 Windows timer 封装，并采用相同的 backend 选择、时间换算和
永久降级策略。否则可能出现 `Executor/EventLoop` 支持微秒，而通过
`TaskQueueFactory` 创建的队列仍然只能按毫秒调度。

如果 `TaskQueueWin` 当前的等待结构不能直接加入 waitable timer handle，应只调整
其 timer 等待部分，保留消息处理、立即任务和退出逻辑。

## 10. 其他平台

公共 `PostDelayedTask` 签名不变：

- Linux/libevent 继续使用 `timerfd` 和微秒/纳秒时间；
- 其他 libevent 后端继续使用 `timeval.tv_usec`；
- macOS/iOS GCD 继续使用纳秒参数；
- stdlib 后端继续保存微秒截止时间并依赖 OS/标准库唤醒能力。

本次不要求其他平台改变 timer 策略，只确保 Windows 改造不会改变公共调用方式。

## 11. `Location` 处理

当前 `Location` 是空类型，后端也未真正消费它。从现有功能看可以删除，但删除会
改变所有任务接口和虚函数签名，并影响外部调用方及未来 tracing 扩展。

为了控制本次改造范围：

- 本次保留 `Location` 及所有相关参数；
- 不改变其 ABI/API；
- 是否实现真实文件名、函数名、行号，或彻底删除，留作独立变更。

## 12. 兼容性与风险控制

### 12.1 保持不变的行为

- `PostTask` 行为不变；
- delayed-task 排序仍使用 `(due_time, sequence_num)`；
- 已到期任务的批量处理方式不变；
- socket 注册、rearm 和人工通知流程不变；
- `Stop`、析构和跨线程 `WakeUp` 流程不变；
- 不支持高分辨率 timer 的系统执行现有代码路径；
- 高分辨率 timer 故障时任务仍通过 legacy timer 执行。

### 12.2 预期代价

支持高分辨率 timer 的 Windows 实例中，所有延迟任务都使用高分辨率唤醒，可能
增加唤醒次数和功耗。该选择适合实时音视频、网络 pacing 等对延迟更敏感的场景。
如果以后需要优先节能，应另行引入显式 precision policy，而不是改变本方案的
fallback 语义。

## 13. 测试计划

本次实现必须在 `tests` 目录提供可直接构建和运行的测试程序，不能只依赖手工
测量。测试分为平台封装测试和现有公开入口的回归测试。

建议新增：

```text
tests/windows_high_resolution_timer_test.cc
```

并在 `tests/CMakeLists.txt` 中新增同名可执行目标：

```cmake
if(WIN32)
  add_executable(windows_high_resolution_timer_test
    windows_high_resolution_timer_test.cc
  )

  target_link_libraries(windows_high_resolution_timer_test
    PRIVATE
      GTest::gtest_main
      ${PROJECT_NAME}
  )

  list(APPEND TEST_EXECUTABLES windows_high_resolution_timer_test)
endif()
```

该目标由现有 `gtest_discover_tests()` 自动注册。文件名、测试目标名和测试用例名
均使用英文。

### 13.1 单元测试

`windows_high_resolution_timer_test` 负责 Windows timer 封装和 backend 状态机，
至少包含以下测试用例：

```text
WindowsHighResolutionTimerTest.ConvertsMicrosecondsToHundredNanoseconds
WindowsHighResolutionTimerTest.ClampsPositiveDelayToMinimumTick
WindowsHighResolutionTimerTest.SaturatesDelayConversionOnOverflow
WindowsHighResolutionTimerTest.FallsBackWhenCreateFunctionIsUnavailable
WindowsHighResolutionTimerTest.FallsBackWhenCreateFails
WindowsHighResolutionTimerTest.UsesHighResolutionBackendWhenCreateSucceeds
WindowsHighResolutionTimerTest.PermanentlyFallsBackWhenArmFails
WindowsHighResolutionTimerTest.CancelsAndClosesHandleOnDestruction
```

- 微秒到 100ns 的正常、最小值和溢出换算；
- 创建函数不存在时选择 legacy backend；
- 创建返回失败时选择 legacy backend；
- 创建成功时选择 high-resolution backend；
- 设置失败后永久降级，并用 legacy timer 安排当前任务；
- `delay <= 0` 作为立即到期处理；
- 新的更早任务可以重新设置 timer；
- 晚于当前 deadline 的任务不丢失；
- 同一 deadline 继续按 sequence number 执行；
- timer signal 时未到期任务不会提前执行；
- Stop/析构正确取消 timer 并关闭 handle。

建议通过 timer API 注入或薄封装 mock 制造创建、设置失败，避免测试依赖运行机器
是否支持高分辨率 timer。

### 13.2 集成测试

不另建一套公开 API 测试框架，而是在现有两个测试程序中覆盖两条真实入口：

- `tests/executor_test.cc`：覆盖 `EventLoopWin` 路径；
- `tests/task_queue_test.cc`：覆盖 `TaskQueueWin`/`TaskQueueFactory` 路径。

建议为两个入口增加对应测试：

```text
ExecutorTest.PostDelayedTaskWithMicrosecondDelay
ExecutorTest.PostMixedImmediateAndMicrosecondDelayedTasks
ExecutorTest.DoesNotRunDelayedTaskBeforeDeadline

TaskQueueTest.PostDelayedTaskWithMicrosecondDelay
TaskQueueTest.PostMixedMicrosecondDelayedTasksInDeadlineOrder
TaskQueueTest.DoesNotRunDelayedTaskBeforeDeadline
```

- `PostDelayedTask(TimeDelta::Micros(100/500/1500))` 可完成；
- 普通和微秒延迟任务交错提交时顺序正确；
- 多线程并发 post 不丢任务；
- task、timer 和 socket 同时 signal 时均能继续处理；
- `EventLoopWin` 与 `TaskQueueWin` 两条入口行为一致；
- 强制 legacy backend 后的行为与改造前一致。

### 13.3 精度测试

精度测试记录目标 deadline 与实际开始时间的差值，并报告 P50、P95、P99 和最大值。
由于 Windows 调度、虚拟机和 CI 负载不可控，自动化测试不应硬性断言每次误差都小于
1ms。功能测试验证“不提前、不丢失、正确 fallback”，性能数据用于观察回归。

为了便于本地评估，可在 `windows_high_resolution_timer_test` 中提供默认禁用的
性能用例，或通过环境变量显式启用。性能用例应输出样本数、P50、P95、P99 和最大
延迟，不能把机器相关的亚毫秒指标作为 CI 成败条件。

## 14. 实施顺序

1. 新增 `HighResolutionWaitableTimer` 封装及可注入的 API 层。
2. 新增 `tests/windows_high_resolution_timer_test.cc`，覆盖换算、能力探测和失败降级。
3. 接入 `EventLoopWin`，保持事件索引与任务处理流程不变。
4. 接入 `TaskQueueWin`，复用同一封装和策略。
5. 在 `executor_test.cc` 和 `task_queue_test.cc` 增加微秒延迟、交错任务、并发 post、
   socket 和 stop 回归测试。
6. 新增 `samples/microsecond_delayed_task_demo.cc` 并接入 `samples/CMakeLists.txt`。
7. 在支持和不支持高分辨率 timer 的 Windows 环境分别采集精度数据。
8. 更新 README，说明微秒输入是 best effort，旧系统会自动回退到毫秒级实现。

## 15. Samples 示例程序

本次实现必须在 `samples` 目录提供一个可独立运行的示例：

```text
samples/microsecond_delayed_task_demo.cc
```

示例目标名使用英文：

```cmake
add_executable(microsecond_delayed_task_demo
  microsecond_delayed_task_demo.cc
)

target_link_libraries(microsecond_delayed_task_demo
  PRIVATE
    ${PROJECT_NAME}
)

if(MSVC)
  target_compile_options(microsecond_delayed_task_demo PRIVATE /W4)
endif()

set_target_properties(microsecond_delayed_task_demo PROPERTIES
  FOLDER "${PROJECT_NAME}/samples"
)
```

该示例使用公共 `PostDelayedTask` 接口，不能直接调用 Windows 私有 timer 类，以确保
演示的是业务调用方真正使用的路径。建议同时覆盖 `Executor` 和默认
`TaskQueueFactory`，或通过命令行参数选择入口：

```text
microsecond_delayed_task_demo --backend=executor
microsecond_delayed_task_demo --backend=task_queue
```

### 15.1 示例行为

程序应执行以下流程：

1. 创建一个 task queue；
2. 预热队列和单调时钟；
3. 分别提交 100us、500us、1000us、1500us 和 5000us 的延迟任务；
4. 每种延迟重复足够次数，例如 1000 次；
5. 记录目标 deadline 和任务实际开始时间；
6. 等待全部任务完成并安全销毁队列；
7. 输出每种目标延迟的样本数、P50、P95、P99、最大误差和提前执行次数。

推荐输出格式：

```text
backend: executor
timer capability: high-resolution or legacy/unknown
requested_us samples p50_late_us p95_late_us p99_late_us max_late_us early
100          1000             ...             ...             ...            ...      0
500          1000             ...             ...             ...            ...      0
1000         1000             ...             ...             ...            ...      0
```

timer capability 只有在公共 API 提供只读诊断能力时才输出准确 backend；否则输出
`unknown`，不要为了示例暴露 Windows 私有 handle。示例的主要用途是观察实际效果，
不是替代自动化测试。

### 15.2 示例约束

- 使用 `CurrentTimestamp()` 等项目单调时钟计算 deadline 和误差；
- 不使用 `Sleep` 模拟微秒级 timer；
- 不忙等；
- 不要求管理员权限；
- 不调用 `timeBeginPeriod`；
- 不把某次超过 1ms 当成程序失败；
- 若任务早于 deadline 执行，应打印错误并返回非零；
- 如果平台 fallback 到 legacy timer，程序仍须正常完成并展示实际误差；
- 非 Windows 平台也允许构建运行，以便比较 libevent/GCD 后端表现。

默认运行规模应在数秒内结束。可以提供英文命令行参数调整样本数，例如：

```text
--samples=1000
--backend=executor|task_queue
```

README 应增加示例构建和运行命令，并明确结果依赖操作系统、硬件、电源策略和当前
负载。

## 16. 验收标准

- 支持的 Windows 上不再把 timer 设置值主动向上取整到 1ms；
- 不支持或创建失败的 Windows 上自动执行现有 timer 路径；
- 设置失败能够永久降级，当前及后续任务均不丢失；
- `EventLoopWin` 和 `TaskQueueWin` 均采用相同策略；
- `windows_high_resolution_timer_test`、`executor_test` 和 `task_queue_test` 中新增的
  对应测试均可由 CMake/CTest 构建和运行；
- `microsecond_delayed_task_demo` 可通过 `samples/CMakeLists.txt` 构建，并能通过
  公共 API 输出微秒延迟统计；
- 普通任务、socket、stop 和任务排序回归测试全部通过；
- 文档明确微秒是输入粒度和 best-effort 能力，而非硬实时承诺。
