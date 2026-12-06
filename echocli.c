#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "hnode.h"

#define ECHOSVR_ID 1234
#define ECHOCLI_ID 5678

int64_t time_now_us(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

int main(int argc, char* argv[]) {
  printf("Hello, world!\n");

  hnode_t* node = hnalloc(ECHOCLI_ID);
  // hnrecv(node, NULL, 0);

  int r = 0;
  hmsg_t* msg_req = hmsg_alloc(sizeof(int64_t)*8);
  hmsg_t* msg_rep = hmsg_alloc(256);
  if (argv[1] && argv[1][0] == 'r') {
    // request
    char resp_buf[128];
    int64_t t1 = time_now_us();
    r = hnrequest(node, ECHOSVR_ID, msg_req, msg_rep, 1000);
    int64_t t2 = time_now_us();
    printf("hnrequest ret=%d, resp_buf=%.*s, time=%ld us\n", r, r, resp_buf,
           t2 - t1);
  } else {
    int count = atoi(argv[1]);
    for (int i = 0; i < count; i++) {
      msg_req->ts[0] = time_now_us();
      
      r = hnsend(node, ECHOSVR_ID, msg_req);
      int64_t t2 = time_now_us();
      printf("hnsend ret=%d, time=%ld us\n", r, t2 - msg_req->ts[0]);
    }
  }
  hmsg_free(msg_req);
  hmsg_free(msg_rep);
  return r;
}