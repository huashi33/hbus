# hbus
process communication framework


TODO
<!-- Function -->
[o] sync -> async
[o] heart-beats
[o] lazy subscrib
[o] aync call handle in recv_cb
[o] don't recv own request

[o] static link to hcore
[o] c++ -> c
[x] auto test base
[x] interface export
[x] atexit
[x] log
[x] muti-thread
<!-- Performance -->
[x] request pool
[x] exec pool
[x] hide nng

完成 SPSC/SPMC/MPMC ring 的性能基准。
支持共享内存零拷贝 Pub/Sub。
完善慢订阅者和进程崩溃恢复机制。
增加 Linux/Windows 跨平台等待唤醒抽象。
输出吞吐、p99、CPU、上下文切换和 cache miss 数据。
与 NNG、ZeroMQ、共享内存队列做可复现对比。

TIPS:
每个msg_id的回复msg_id为 (UINT16_MAX-msg_id),所以msg_id 需要小于INT16_MAX










