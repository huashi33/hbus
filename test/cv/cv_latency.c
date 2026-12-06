/*
 * cv_latency.c - 测试 pthread 条件变量的唤醒延迟
 *
 * 测量方法:
 *   唤醒方(signaler)在调用 pthread_cond_signal 前记录时间戳 t_signal,
 *   等待方(waiter)从 pthread_cond_wait 返回后立即记录 t_wake,
 *   唤醒延迟 = t_wake - t_signal。
 *   等待方处理完后通过第二个条件变量回 ack,唤醒方收到 ack 后休眠 interval
 *   再发起下一轮,确保每一轮等待方都已真正睡眠在内核 futex 上。
 *
 * 两种模式:
 *   线程模式(默认): 同一进程内两个线程,普通条件变量
 *   进程模式(-p)  : fork 出两个进程,条件变量放在共享内存中并设置
 *                   PTHREAD_PROCESS_SHARED(与 hrb.c 中的用法一致)
 *
 * 编译:
 *   gcc -Wall -Wextra -O2 -o cv_latency cv_latency.c -lpthread -lm
 *
 * 示例:
 *   ./cv_latency                       # 线程模式, 10000 次, 间隔 1000us
 *   ./cv_latency -p -n 100000 -i 200   # 进程模式
 *   ./cv_latency -a 2 -b 3             # 唤醒方绑核 2, 等待方绑核 3
 *   sudo ./cv_latency -r 80            # SCHED_FIFO 优先级 80
 *   ./cv_latency -u                    # 解锁后再 signal
 *   ./cv_latency -o lat.txt            # 输出每次延迟原始数据(ns)
 */
#define _GNU_SOURCE
#include <errno.h>
#include <getopt.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CHECK(expr)                                                          \
  do {                                                                       \
    int _rc = (expr);                                                        \
    if (_rc != 0) {                                                          \
      fprintf(stderr, "%s:%d: %s failed: %s\n", __FILE__, __LINE__, #expr,   \
              strerror(_rc));                                                \
      exit(1);                                                               \
    }                                                                        \
  } while (0)

typedef struct {
  long iters;          /* 统计的轮数 */
  long warmup;         /* 预热轮数, 不计入统计 */
  long interval_us;    /* 每轮之间唤醒方休眠的时间 */
  int process_mode;    /* 1: 跨进程 */
  int signal_unlocked; /* 1: 先解锁再 signal */
  int cpu_signaler;    /* -1 表示不绑核 */
  int cpu_waiter;
  int rt_prio;         /* 0 表示不设置实时调度 */
  const char *out_file;
} cfg_t;

typedef struct {
  pthread_mutex_t mutex;
  pthread_cond_t req; /* signaler -> waiter */
  pthread_cond_t ack; /* waiter -> signaler */
  uint64_t seq;       /* 唤醒方发起的轮次 */
  uint64_t acked;     /* 等待方已确认的轮次 */
  int64_t t_signal;   /* 本轮 signal 前的时间戳(ns) */
  int ready;          /* 等待方已就绪 */
  int64_t lat[];      /* 每轮延迟(ns) */
} shared_t;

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

/* 设置当前线程的 CPU 亲和性和实时优先级 */
static void setup_thread(int cpu, int rt_prio, const char *who) {
  if (cpu >= 0) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    int rc = pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
    if (rc != 0)
      fprintf(stderr, "[%s] bind cpu %d failed: %s\n", who, cpu, strerror(rc));
  }
  if (rt_prio > 0) {
    struct sched_param sp = {.sched_priority = rt_prio};
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (rc != 0)
      fprintf(stderr, "[%s] set SCHED_FIFO %d failed: %s\n", who, rt_prio,
              strerror(rc));
  }
}

static shared_t *shared_create(const cfg_t *c) {
  size_t size = sizeof(shared_t) + sizeof(int64_t) * (size_t)c->iters;
  shared_t *s;
  if (c->process_mode) {
    s = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS,
             -1, 0);
    if (s == MAP_FAILED) {
      perror("mmap");
      exit(1);
    }
  } else {
    s = malloc(size);
    if (!s) {
      perror("malloc");
      exit(1);
    }
  }
  /* 预先触碰所有页面, 避免测量过程中缺页 */
  memset(s, 0, size);

  int pshared = c->process_mode ? PTHREAD_PROCESS_SHARED : PTHREAD_PROCESS_PRIVATE;

  pthread_mutexattr_t ma;
  CHECK(pthread_mutexattr_init(&ma));
  CHECK(pthread_mutexattr_setpshared(&ma, pshared));
  CHECK(pthread_mutex_init(&s->mutex, &ma));
  pthread_mutexattr_destroy(&ma);

  pthread_condattr_t ca;
  CHECK(pthread_condattr_init(&ca));
  CHECK(pthread_condattr_setpshared(&ca, pshared));
  CHECK(pthread_condattr_setclock(&ca, CLOCK_MONOTONIC));
  CHECK(pthread_cond_init(&s->req, &ca));
  CHECK(pthread_cond_init(&s->ack, &ca));
  pthread_condattr_destroy(&ca);
  return s;
}

static void shared_destroy(shared_t *s, const cfg_t *c) {
  pthread_cond_destroy(&s->req);
  pthread_cond_destroy(&s->ack);
  pthread_mutex_destroy(&s->mutex);
  if (c->process_mode)
    munmap(s, sizeof(shared_t) + sizeof(int64_t) * (size_t)c->iters);
  else
    free(s);
}

/*
 * 等待方: 除了在 cond_wait 内部, 始终持有 mutex。
 * 因此唤醒方修改 seq 时, 等待方必然已经进入 cond_wait。
 */
static void waiter_run(shared_t *s, const cfg_t *c) {
  setup_thread(c->cpu_waiter, c->rt_prio, "waiter");

  long total = c->warmup + c->iters;
  uint64_t last = 0;

  CHECK(pthread_mutex_lock(&s->mutex));
  s->ready = 1;
  CHECK(pthread_cond_signal(&s->ack));
  for (long i = 0; i < total; i++) {
    while (s->seq == last) CHECK(pthread_cond_wait(&s->req, &s->mutex));
    int64_t t_wake = now_ns();

    last = s->seq;
    if (i >= c->warmup) s->lat[i - c->warmup] = t_wake - s->t_signal;
    s->acked = last;
    CHECK(pthread_cond_signal(&s->ack));
  }
  CHECK(pthread_mutex_unlock(&s->mutex));
}

static void signaler_run(shared_t *s, const cfg_t *c) {
  setup_thread(c->cpu_signaler, c->rt_prio, "signaler");

  CHECK(pthread_mutex_lock(&s->mutex));
  while (!s->ready) CHECK(pthread_cond_wait(&s->ack, &s->mutex));
  CHECK(pthread_mutex_unlock(&s->mutex));

  long total = c->warmup + c->iters;
  for (long i = 0; i < total; i++) {
    /* 给等待方足够时间真正睡到内核 futex 上 */
    sleep_us(c->interval_us);

    CHECK(pthread_mutex_lock(&s->mutex));
    s->seq++;
    if (c->signal_unlocked) {
      s->t_signal = now_ns();
      CHECK(pthread_mutex_unlock(&s->mutex));
      CHECK(pthread_cond_signal(&s->req));
    } else {
      s->t_signal = now_ns();
      CHECK(pthread_cond_signal(&s->req));
      CHECK(pthread_mutex_unlock(&s->mutex));
    }

    CHECK(pthread_mutex_lock(&s->mutex));
    while (s->acked != s->seq) CHECK(pthread_cond_wait(&s->ack, &s->mutex));
    CHECK(pthread_mutex_unlock(&s->mutex));
  }
}

static void *waiter_thread(void *arg) {
  void **a = arg;
  waiter_run(a[0], a[1]);
  return NULL;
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

/* clock_gettime 本身的开销, 用于评估测量误差 */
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

  printf("\nwake-up latency (us), samples=%ld\n", n);
  printf("  min     : %10.3f\n", s->lat[0] / 1000.0);
  printf("  avg     : %10.3f\n", avg / 1000.0);
  printf("  stddev  : %10.3f\n", sd / 1000.0);
  printf("  p50     : %10.3f\n", percentile(s->lat, n, 50) / 1000.0);
  printf("  p90     : %10.3f\n", percentile(s->lat, n, 90) / 1000.0);
  printf("  p99     : %10.3f\n", percentile(s->lat, n, 99) / 1000.0);
  printf("  p99.9   : %10.3f\n", percentile(s->lat, n, 99.9) / 1000.0);
  printf("  p99.99  : %10.3f\n", percentile(s->lat, n, 99.99) / 1000.0);
  printf("  max     : %10.3f\n", s->lat[n - 1] / 1000.0);

  /* 简单的对数分布直方图 */
  static const int64_t bounds_us[] = {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 10000};
  const int nb = sizeof(bounds_us) / sizeof(bounds_us[0]);
  long cnt[sizeof(bounds_us) / sizeof(bounds_us[0]) + 1] = {0};
  for (long i = 0; i < n; i++) {
    int b = 0;
    while (b < nb && s->lat[i] >= bounds_us[b] * 1000) b++;
    cnt[b]++;
  }
  printf("\nhistogram:\n");
  for (int b = 0; b <= nb; b++) {
    if (!cnt[b]) continue;
    if (b == 0)
      printf("  [      0, %6lld) us : %8ld  %6.2f%%\n", (long long)bounds_us[0],
             cnt[b], 100.0 * cnt[b] / n);
    else if (b == nb)
      printf("  [%7lld,    inf) us : %8ld  %6.2f%%\n",
             (long long)bounds_us[nb - 1], cnt[b], 100.0 * cnt[b] / n);
    else
      printf("  [%7lld, %6lld) us : %8ld  %6.2f%%\n",
             (long long)bounds_us[b - 1], (long long)bounds_us[b], cnt[b],
             100.0 * cnt[b] / n);
  }
}

static void usage(const char *prog) {
  fprintf(stderr,
          "usage: %s [options]\n"
          "  -n N     iterations measured (default 10000)\n"
          "  -w N     warmup iterations (default 100)\n"
          "  -i US    interval between signals in us (default 1000)\n"
          "  -p       process mode (fork + PTHREAD_PROCESS_SHARED)\n"
          "  -u       call pthread_cond_signal after unlocking mutex\n"
          "  -a CPU   bind signaler to CPU\n"
          "  -b CPU   bind waiter to CPU\n"
          "  -r PRIO  use SCHED_FIFO with priority PRIO (needs root/CAP_SYS_NICE)\n"
          "  -o FILE  dump raw latencies (ns) to FILE\n"
          "  -h       show this help\n",
          prog);
}

int main(int argc, char **argv) {
  cfg_t c = {
      .iters = 10000,
      .warmup = 100,
      .interval_us = 1000,
      .cpu_signaler = -1,
      .cpu_waiter = -1,
  };

  int opt;
  while ((opt = getopt(argc, argv, "n:w:i:pua:b:r:o:h")) != -1) {
    switch (opt) {
      case 'n': c.iters = atol(optarg); break;
      case 'w': c.warmup = atol(optarg); break;
      case 'i': c.interval_us = atol(optarg); break;
      case 'p': c.process_mode = 1; break;
      case 'u': c.signal_unlocked = 1; break;
      case 'a': c.cpu_signaler = atoi(optarg); break;
      case 'b': c.cpu_waiter = atoi(optarg); break;
      case 'r': c.rt_prio = atoi(optarg); break;
      case 'o': c.out_file = optarg; break;
      case 'h': usage(argv[0]); return 0;
      default: usage(argv[0]); return 1;
    }
  }
  if (c.iters <= 0 || c.warmup < 0 || c.interval_us < 0) {
    usage(argv[0]);
    return 1;
  }

  printf("mode=%s signal=%s iters=%ld warmup=%ld interval=%ldus "
         "cpu(signaler=%d waiter=%d) rt_prio=%d\n",
         c.process_mode ? "process" : "thread",
         c.signal_unlocked ? "after-unlock" : "under-lock", c.iters, c.warmup,
         c.interval_us, c.cpu_signaler, c.cpu_waiter, c.rt_prio);
  printf("clock_gettime overhead: %.1f ns\n", clock_overhead_ns());

  shared_t *s = shared_create(&c);

  if (c.process_mode) {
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
  } else {
    pthread_t tid;
    void *args[2] = {s, &c};
    CHECK(pthread_create(&tid, NULL, waiter_thread, args));
    signaler_run(s, &c);
    CHECK(pthread_join(tid, NULL));
  }

  report(s, &c);
  shared_destroy(s, &c);
  return 0;
}
