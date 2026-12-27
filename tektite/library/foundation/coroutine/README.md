# rainy-toolkit-foundation-coroutine

链接 `rainy-toolkit-foundation-coroutine`，以 C++20 编译并包含
`<rainy/foundation/coroutine/coroutine.hpp>`。库仅链接 core 和 concurrency。

> **默认队列必须由调用方驱动。** 在注册回调的线程调用 `flush()` 或
> `microtask_executor::drain_current_thread()`。这两个函数返回本轮执行的回调数。
> `wait()` 和 `get()` 只阻塞，不排空队列。在同一线程等待依赖其队列的结果会死锁。
> 工作线程尚未提交任务时，一次 flush 可能返回 0。请持续驱动队列，直到目标完成。

| 行为 | coroutine::promise | concurrency::monad_future |
| --- | --- | --- |
| 默认调度 | 排入注册线程的微任务队列 | 可同步内联 |
| finally 失败 | 覆盖原值或原异常 | 忽略清理异常 |
| 组合 | all、all_settled、race、any | 以单链续接为主 |
| 协程 | await(p) 和 task | 先用 from_monad_future 适配 |
| 用途 | 新的 JS 风格调用链 | 兼容已有调用方 |

## 三项设计决策

1. **DEC-1** 默认执行器是线程局部队列。后续节点继承上一节点的执行器。仅在明确需要同步时传入
   `inline_executor()`。显式传入的执行器必须比整条链活得久。使用 I/O 时另行链接
   `rainy-toolkit-foundation-io-context`，包含 `<rainy/foundation/io/io_context.hpp>`，
   构造 `io_executor ex(ctx)`，调用 `p.then(fn, ex)` 并驱动 `ctx.run()`。
   `ctx` 与 `ex` 必须保持有效直到所有续接执行结束。
2. **DEC-2** 只支持 `from_monad_future(rainy::utility::move(f))` 与共享版本 `from_monad_future(shared)`。
   注册异常和上游异常转为拒绝。若旧执行器提交失败导致源永不结算，适配结果也可能一直待定，不会自行超时。
   当前旧库的 void 版本无法用 then 注册无参回调，暂不支持适配该特化。新库的 promise<void> 和 task<void> 可独立使用。
3. **DEC-3** task 立即开始执行，直到首次实际挂起。可直接 co_await 一次，重复等待抛出 logic_error。
   子任务异常在父任务的等待点重新抛出。使用 `task.as_promise().then(fn)` 接入普通链。

## 结果与生命周期

`make()` 返回三元组。第一次 resolve 或 reject 生效，后续调用被忽略。
最后一对结算函数销毁且结果仍待定时，观察者收到带 broken_chain 的 system_error。
单独丢弃读端不会取消仍持有结算函数的工作线程。成功回调通过常量引用读取值，get 按值复制。
finally 无参数，返回异步结果时等待清理结束，再透传原终态。清理失败优先。

all 按输入顺序返回元组，void 占位使用 rainy::utility::monostate。all_settled 保存每个输入的终态。
race 和 any 要求同类型输入。空 all 与 all_settled 立即兑现，空 race 保持待定，
空 any 立即拒绝。any 全部失败时，aggregate_error::errors 按输入顺序保存异常。

## 完整示例

构建并运行 `rainy-coroutine-demo`。示例线程模拟异步完成，不需要网络连接。

```cpp
#include <rainy/core/text/print.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/coroutine/coroutine.hpp>
using namespace rainy::foundation::coroutine;

promise<int> fetch_status() {
    auto [p, resolve, reject] = promise<int>::make();
    rainy::foundation::concurrency::thread([resolve = rainy::utility::move(resolve)] { resolve(200); }).detach();
    return p;
}
task<int> compute() {
    int a = co_await await(fetch_status());
    int b = co_await await(fetch_status());
    co_return a + b;
}
task<int> outer() {
    int v = co_await compute();
    co_return v + 1;
}
int main() {
    auto log = fetch_status()
                   .then([](int code) { return code == 200 ? "ok" : "bad"; })
                   .then([](const char *s) { rainy::core::text::println("{}", s); })
                   .catch_error([](std::exception_ptr e) {
                       try {
                           std::rethrow_exception(e);
                       } catch (const rainy::core::exceptions::exception &ex) {
                           rainy::core::text::println("err: {}", ex.what());
                       } catch (...) {
                           rainy::core::text::println("request failed");
                           throw;
                       }
                   })
                   .finally([] { rainy::core::text::println("done"); });
    auto both = all(fetch_status(), fetch_status());
    auto result = outer().as_promise();
    while (log.is_pending() || both.is_pending() || result.is_pending()) {
        flush();
        rainy::foundation::concurrency::this_thread::yield();
    }
    log.get();
    auto [a, b] = both.get();
    rainy::core::text::println("{} + {} + 1 = {}", a, b, result.get());
    return result.get() == 401 ? 0 : 1;
}
```
