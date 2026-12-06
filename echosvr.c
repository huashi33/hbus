#include <stdio.h>
#include "hnode.h"
#include <string.h>
#include <time.h>
#include "htool.h"
#define ECHOSVR_ID 1234
#define ECHOCLI_ID 5678

static void recv_cb(hnode_t *node, hmsg_t *msg) {
  msg->ts[3] = time_now_us();

  printf("recv_cb: src_id=%d, len=%d\n", msg->src_id, msg->len);
  printf("[0] %ld us , %ld us\n", msg->ts[0],msg->ts[1] - msg->ts[0]);
  printf("[1] %ld us , %ld us\n", msg->ts[1],msg->ts[2] - msg->ts[1]);
  printf("[2] %ld us , %ld us\n", msg->ts[2],msg->ts[3] - msg->ts[2]);
  printf("[3] %ld us , %ld us\n", msg->ts[3],msg->ts[3] - msg->ts[0]);
}

int main(int argc, char* argv[]) {
  printf("Hello, world!\n");
  
  hnode_t* node = hnalloc(ECHOSVR_ID);
  int r = hnrecv(node,4096, recv_cb, 0x01);
  hnfree(node);
  return r;
}