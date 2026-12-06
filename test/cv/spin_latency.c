/*
 * spin_latency.c - 测试进程间"忙轮询 / 先自旋再睡 futex / 直接 futex"的唤醒延迟
 *
 * 与 cv_latency.c 的测量方法相同:
 *   唤醒方(signaler)发布新序号前记录 t_signal,
 *   等待方(waiter)观察到新序号后立即记录 t_wake,
 *   唤醒延迟 = t_wake - t_signal。
 *   等待方写回 ack, 唤醒方收到 ack 后休眠 interval 再发起下一轮。
 *
 * 两个进程通过 fork 共享一块 MAP_SHARED 匿名内存。
 *
 * 三种等待方式(-m):
 *   spin   : 等待方一直自旋读取序号, 从不进内核
 *   hybrid : 先自旋 -s 微秒, 仍未等到则睡到 futex 上
 *   futex  : 直接睡到 futex 上(等价于 hybrid 且 -s 0), 作为对照
 *
 * hybrid/futex 的唤醒协议:
 *   等待方: sleeping = 1; 若 seq 仍未变化则 FUTEX_WAIT(&seq, last); sleeping = 0
 *   唤醒方: seq++;  若 sleeping == 1 则 FUTEX_WAKE(&seq)
 *   两边都用 seq_cst 原子操作, 保证"等待方看到新 seq"与"唤醒方看到 sleeping"
 *   至少有一个成立, 因此不会丢失唤醒; 等待方没睡时唤醒方也不进内核。
 *
 * 编译:
 *   gcc -Wall -Wextra -O2 -o spin_latency spin_latency.c -lm
 *
 * 示例:
 *   ./spin_latency -m spin   -a 2 -b 3
 *   ./spin_latency -m hybrid -a 2 -b 3 -s 50 -i 20    # 间隔小于自旋时间, 走自旋
 *   ./spin_latency -m hybrid -a 2 -b 3 -s 50 -i 200   # 间隔大于自旋时间, 走 futex
 *   ./spin_latency -m futex  -a 2 -b 3
 */
#define _GNU_SOURCE
#include <errno.h>
#include <getopt.h>
#include <linux/futex.h>
#include <math.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { MODE_SPIN, MODE_HYBRID, MODE_FUTEX };
static const char *mode_names[] = {"spin", "hybrid", "futex"};

typedef struct {
  int mode;
  long iters;
  long warmup;
  long interval_us;
  long spin_us;     /* hybrid 模式下的自旋时长 */
  int cpu_signaler; /* -1 表示不绑核 */
  int cpu_waiter;
  int rt_prio;
  const char *out_file;
} cfg_t;

typedef struct {
  /* seq 是 futex 字, 单独占一个缓存行, 避免和 ack 互相干扰 */
  _Alignas(64) _Atomic uint32_t seq;
  _Atomic uint32_t sleeping;
  int64_t t_signal;
  _Alignas(64) _Atomic uint32_t ack;
  _Atomic uint32_t ready;
  long slept; /* 等待方实际进入 futex 睡眠的轮数(仅统计轮) */
  _Alignas(64) int64_t lat[];
} shared_t;

static inline void cpu_relax(void) {
#if defined(__x86_64__) || defined(__i386__)
  __builtin_ia32_pause();
#elif defined(__aarch64__)
  __asm__ __volatile__("yield");
#endif
}

static inline int64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void sleep_us(long us) {
  if (us <= 0) return;
  struct timespec ts = {us / 1000000, (us % 1000000) * 1000};
  while (clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, &ts) == EINTR) {
  }
}

/*
 * 唤醒方用自旋计时实现轮次间隔。nanosleep 受 timer slack(默认 50us)影响,
 * 20us 的睡眠实际会睡 70us 以上, 会让 hybrid 模式的测试条件失真。
 */
static void busy_wait_us(long us) {
  if (us <= 0) return;
  int64_t end = now_ns() + (int64_t)us * 1000;
  while (now_ns() < end) cpu_relax();
}

/* 共享内存跨进程, 不能用 FUTEX_PRIVATE_FLAG */
static long futex_wait(_Atomic uint32_t *addr, uint32_t val) {
  return syscall(SYS_futex, (uint32_t *)addr, FUTEX_WAIT, val, NULL, NULL, 0);
}

static long futex_wake(_Atomic uint32_t *addr, int n) {
  return syscall(SYS_futex, (uint32_t *)addr, FUTEX_WAKE, n, NULL, NULL, 0);
}

static void setup_cpu(int cpu, int rt_prio, const char *who) {
  if (cpu >= 0) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    if (sched_setaffinity(0, sizeof(set), &set) != 0)
      fprintf(stderr, "[%s] bind cpu %d failed: %s\n", who, cpu, strerror(errno));
  }
  if (rt_prio > 0) {
    struct sched_param sp = {.sched_priority = rt_prio};
    if (sched_setscheduler(0, SCHED_FIFO, &sp) != 0)
      fprintf(stderr, "[%s] set SCHED_FIFO %d failed: %s\n", who, rt_prio,
              strerror(errno));
  }
}

static void waiter_run(shared_t *s, const cfg_t *c) {
  setup_cpu(c->cpu_waiter, c->rt_prio, "waiter");

  const int64_t spin_ns =
      c->mode == MODE_FUTEX ? 0 : (int64_t)c->spin_us * 1000;
  long total = c->warmup + c->iters;
  uint32_t last = 0;
  long slept = 0;

  atomic_store(&s->ready, 1);

  for (long i = 0; i < total; i++) {
    uint32_t cur;
    int did_sleep = 0;
    int64_t t0 = c->mode == MODE_SPIN ? 0 : now_ns();

    while ((cur = atomic_load_explicit(&s->seq, memory_order_acquire)) == last) {
      if (c->mode == MODE_SPIN || now_ns() - t0 < spin_ns) {
        cpu_relax();
        continue;
      }
      atomic_store(&s->sleeping, 1); /* seq_cst */
      if (atomic_load(&s->seq) == last) {
        did_sleep = 1;
        futex_wait(&s->seq, last); /* EAGAIN/EINTR/虚假唤醒都回到循环重新检查 */
      }
      atomic_store_explicit(&s->sleeping, 0, memory_order_relaxed);
    }
    int64_t t_wake = now_ns();

    last = cur;
    if (i >= c->warmup) {
      s->lat[i - c->warmup] = t_wake - s->t_signal;
      slept += did_sleep;
    }
    atomic_store_explicit(&s->ack, cur, memory_order_release);
  }
  s->slept = slept;
}

static void signaler_run(shared_t *s, const cfg_t *c) {
  setup_cpu(c->cpu_signaler, c->rt_prio, "signaler");

  while (!atomic_load(&s->ready)) sleep_us(100);

  long total = c->warmup + c->iters;
  for (uint32_t i = 1; i <= (uint32_t)total; i++) {
    busy_wait_us(c->interval_us);

    s->t_signal = now_ns();
    atomic_store(&s->seq, i); /* seq_cst, 同时发布 t_signal */
    if (c->mode != MODE_SPIN && atomic_load(&s->sleeping))
      futex_wake(&s->seq, 1);

    /* 回程不计入测量, 直接自旋等 ack */
    while (atomic_load_explicit(&s->ack, memory_order_acquire) != i) cpu_relax();
  }
}

static int cmp_i64(const void *a, const void *b) {
  int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
  return (x > y) - (x < y);
}

static int64_t percentile(const int64_t *sorted, long n, double p) {
  long idx = (long)ceil(p / 100.0 * (double)n) - 1;
  if (idx < 0) idx = 0;
  if (idx >= n) idx = n - 1;
  return sorted[idx];
}

static double clock_overhead_ns(void) {
  const int loops = 1000000;
  int64_t t0 = now_ns();
  for (int i = 0; i < loops; i++) (void)now_ns();
  return (double)(now_ns() - t0) / loops;
}

static void report(shared_t *s, const cfg_t *c) {
  long n = c->iters;

  if (c->out_file) {
    FILE *fp = fopen(c->out_file, "w");
    if (!fp) {
      perror(c->out_file);
    } else {
      for (long i = 0; i < n; i++) fprintf(fp, "%lld\n", (long long)s->lat[i]);
      fclose(fp);
    }
  }

  double sum = 0, sq = 0;
  for (long i = 0; i < n; i++) {
    sum += (double)s->lat[i];
    sq += (double)s->lat[i] * (double)s->lat[i];
  }
  double avg = sum / n;
  double var = sq / n - avg * avg;
  double sd = var > 0 ? sqrt(var) : 0;

  qsort(s->lat, (size_t)n, sizeof(int64_t), cmp_i64);

  printf("\nwake-up latency (us), samples=%ld, slept in futex=%ld (%.2f%%)\n", n,
         s->slept, 100.0 * s->slept / n);
  printf("  min     : %10.3f\n", s->lat[0] / 1000.0);
  printf("  avg     : %10.3f\n", avg / 1000.0);
  printf("  stddev  : %10.3f\n", sd / 1000.0);
  printf("  p50     : %10.3f\n", percentile(s->lat, n, 50) / 1000.0);
  printf("  p90     : %10.3f\n", percentile(s->lat, n, 90) / 1000.0);
  printf("  p99     : %10.3f\n", percentile(s->lat, n, 99) / 1000.0);
  printf("  p99.9   : %10.3f\n", percentile(s->lat, n, 99.9) / 1000.0);
  printf("  p99.99  : %10.3f\n", percentile(s->lat, n, 99.99) / 1000.0);
  printf("  max     : %10.3f\n", s->lat[n - 1] / 1000.0);

  /* 忙轮询的延迟在亚微秒级, 直方图下限从 0.1us 开始 */
  static const int64_t bounds_ns[] = {100,   200,   500,    1000,   2000,  5000,
                                      10000, 20000, 50000, 100000, 1000000};
  enum { NB = sizeof(bounds_ns) / sizeof(bounds_ns[0]) };
  long cnt[NB + 1] = {0};
  for (long i = 0; i < n; i++) {
    int b = 0;
    while (b < NB && s->lat[i] >= bounds_ns[b]) b++;
    cnt[b]++;
  }
  printf("\nhistogram:\n");
  for (int b = 0; b <= NB; b++) {
    if (!cnt[b]) continue;
    double lo = b == 0 ? 0 : bounds_ns[b - 1] / 1000.0;
    if (b == NB)
      printf("  [%8.1f,      inf) us : %8ld  %6.2f%%\n", lo, cnt[b],
             100.0 * cnt[b] / n);
    else
      printf("  [%8.1f, %8.1f) us : %8ld  %6.2f%%\n", lo,
             bounds_ns[b] / 1000.0, cnt[b], 100.0 * cnt[b] / n);
  }
}

static void usage(const char *prog) {
  fprintf(stderr,
          "usage: %s [options]\n"
          "  -m MODE  spin | hybrid | futex (default hybrid)\n"
          "  -s US    spin time before sleeping in hybrid mode (default 50)\n"
          "  -n N     iterations measured (default 10000)\n"
          "  -w N     warmup iterations (default 100)\n"
          "  -i US    interval between signals in us (default 200)\n"
          "  -a CPU   bind signaler to CPU\n"
          "  -b CPU   bind waiter to CPU\n"
          "  -r PRIO  use SCHED_FIFO with priority PRIO (needs root/CAP_SYS_NICE)\n"
          "  -o FILE  dump raw latencies (ns) to FILE\n"
          "  -h       show this help\n",
          prog);
}

int main(int argc, char **argv) {
  cfg_t c = {
      .mode = MODE_HYBRID,
      .iters = 10000,
      .warmup = 100,
      .interval_us = 200,
      .spin_us = 50,
      .cpu_signaler = -1,
      .cpu_waiter = -1,
  };

  int opt;
  while ((opt = getopt(argc, argv, "m:s:n:w:i:a:b:r:o:h")) != -1) {
    switch (opt) {
      case 'm':
        if (!strcmp(optarg, "spin")) c.mode = MODE_SPIN;
        else if (!strcmp(optarg, "hybrid")) c.mode = MODE_HYBRID;
        else if (!strcmp(optarg, "futex")) c.mode = MODE_FUTEX;
        else { usage(argv[0]); return 1; }
        break;
      case 's': c.spin_us = atol(optarg); break;
      case 'n': c.iters = atol(optarg); break;
      case 'w': c.warmup = atol(optarg); break;
      case 'i': c.interval_us = atol(optarg); break;
      case 'a': c.cpu_signaler = atoi(optarg); break;
      case 'b': c.cpu_waiter = atoi(optarg); break;
      case 'r': c.rt_prio = atoi(optarg); break;
      case 'o': c.out_file = optarg; break;
      case 'h': usage(argv[0]); return 0;
      default: usage(argv[0]); return 1;
    }
  }
  if (c.iters <= 0 || c.warmup < 0 || c.interval_us < 0 || c.spin_us < 0 ||
      c.warmup + c.iters > UINT32_MAX) {
    usage(argv[0]);
    return 1;
  }

  printf("mode=%s", mode_names[c.mode]);
  if (c.mode == MODE_HYBRID) printf(" spin=%ldus", c.spin_us);
  printf(" iters=%ld warmup=%ld interval=%ldus cpu(signaler=%d waiter=%d) "
         "rt_prio=%d\n",
         c.iters, c.warmup, c.interval_us, c.cpu_signaler, c.cpu_waiter,
         c.rt_prio);
  printf("clock_gettime overhead: %.1f ns\n", clock_overhead_ns());

  size_t size = sizeof(shared_t) + sizeof(int64_t) * (size_t)c.iters;
  shared_t *s = mmap(NULL, size, PROT_READ | PROT_WRITE,
                     MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (s == MAP_FAILED) {
    perror("mmap");
    return 1;
  }
  memset(s, 0, size); /* 预先触碰所有页面, 避免测量过程中缺页 */

  fflush(stdout);
  pid_t pid = fork();
  if (pid < 0) {
    perror("fork");
    return 1;
  }
  if (pid == 0) {
    waiter_run(s, &c);
    _exit(0);
  }
  signaler_run(s, &c);

  int status;
  if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) ||
      WEXITSTATUS(status) != 0) {
    fprintf(stderr, "waiter process exited abnormally\n");
    return 1;
  }

  report(s, &c);
  munmap(s, size);
  return 0;
}
