#include "hnode.h"

#include <pthread.h>
#include <stdlib.h>

#include "hrb.h"
#include "hshm.h"
#include <stdio.h>
#include <string.h>
#include "htool.h"
struct hnode_ {
  uint16_t id;
  hrb_t* revc_rb;
  void* ctx;
  int running;
  size_t recv_msg_size;
  hmsg_t* recv_msg;
  hnrecv_t recv_cb;
  pthread_t tid;

  hshm_t* recvrb_shm;
  size_t recvrb_shm_size;
};
static void hn_getchannelname(int node_id, char* name, size_t name_size) {
  // pid_t pid = getpid();
  snprintf(name, name_size - 1, "/hbus_%d.db", node_id);
  name[name_size - 1] = '\0';
}
static int hn_getrb(uint16_t id, hrb_t** rb) {
  static hshm_t* sendrb_shm[8];
  hrb_t* send_rb = NULL;
  int free_shm_slot_index = -1;
  size_t send_svr_num = sizeof(sendrb_shm) / sizeof(sendrb_shm[0]);
  for (size_t i = 0; i < send_svr_num; i++) {
    if (sendrb_shm[i]) {
      send_rb = (hrb_t*)sendrb_shm[i];
      if(send_rb->tag == id){
        *rb = send_rb;
        return HNRET_OK;
      }
    }
    else{
      free_shm_slot_index = i;
    }
  }

  if(-1 == free_shm_slot_index){
    return HNRET_ERR_GETSENDRQ;
  }

  char name[32] = {0};
  hn_getchannelname(id, name, sizeof(name));
  hshm_t *send_shm = hshm_open(name,0,HSHM_FLAG_ATTACH);
  if(NULL == send_shm){
    return HNRET_ERR_GETSENDSHM;
  }

  sendrb_shm[free_shm_slot_index] = send_shm;
  send_rb = (hrb_t*)hshm_addr(send_shm);
  *rb = send_rb;

  return HNRET_OK;

}

static int hn_readmsg(hnode_t* node) {
  int r = 0;
  // hmsg_t msg_tmp;
  hrb_pop_wait(node->revc_rb, node->recv_msg, HMSG_HEAD_SIZE);
  node->recv_msg->ts[2] = time_now_us();
  // check header
  if (node->recv_msg->magic != HMSG_MAGIC) {
    return HNRET_ERR_MSG;
  }
  // TODO: check msg

  if (node->recv_msg->len > node->recv_msg_size) {
    node->recv_msg =
        (hmsg_t*)realloc(node->recv_msg, HMSG_WHOLE_SIZE(node->recv_msg));
  }

  // TODO:optimize double lock
  return hrb_pop(node->revc_rb, node->recv_msg->data, node->recv_msg->len);
}


static int hn_onrecv_thread(hnode_t* node) {
  char name[32] = {0};
  hn_getchannelname(node->id, name, sizeof(name));
  size_t rq_whole_size = hrb_whole_size(node->recvrb_shm_size);
  node->recvrb_shm = hshm_open(name, rq_whole_size, HSHM_FLAG_CREATE);
  node->revc_rb = hrb_init(hshm_addr(node->recvrb_shm), rq_whole_size,node->id, 0);

  node->recv_msg = hmsg_alloc(node->recv_msg_size);

  node->running = 1;
  while (node->running) {
    if (HRB_OK == hn_readmsg(node)) {
      // TODO:thread pool
      node->recv_cb(node, node->recv_msg);
    }
  }
  hrb_destroy(node->revc_rb);
  hshm_close(node->recvrb_shm);
  hmsg_free(node->recv_msg);
  return 0;
}

hnode_t* hnalloc(uint16_t id) {
  hnode_t* node = (hnode_t*)malloc(sizeof(hnode_t));
  node->id = id;
  // memset(node->sendrb_shm,0,sizeof(node->sendrb_shm));
  return node;
}

void hnfree(hnode_t* node) {
  if (node) {
    free(node);
  }
}

int hnrecv(hnode_t* node, size_t recv_buf_size, hnrecv_t recv_cb, int flags) {
  if (0x01 & flags) {
    node->recv_msg_size = 256;
    node->recv_cb = recv_cb;
    node->recvrb_shm_size = recv_buf_size;

    // enable recv_cb
    if (0x02 & flags) {
      // thread
      node->tid = 0;
      pthread_create(&node->tid, NULL, (void*)hn_onrecv_thread, node);
    } else {
      // no thread
      return hn_onrecv_thread(node);
    }
  }
}
int hnsend(hnode_t* node, uint16_t dest_id, hmsg_t* msg) {
  int ret = 0;
  hrb_t* rb = NULL;
  if (ret = hn_getrb(dest_id, &rb)) {
    return ret;
  }
  if (!msg || msg->len == 0 || sizeof(hmsg_t) + msg->len > rb->cap) {
    return HNRET_ERR_MSG;
  }
  msg->magic = HMSG_MAGIC;
  msg->check = 0;
  msg->src_id = node->id;
  msg->dest_id = dest_id;
  msg->len = msg->len;
  msg->ts[1] = time_now_us();
  return hrb_push(rb, msg, sizeof(hmsg_t) + msg->len);
}
// int hnexec(hnode_t *node);

int hnrequest(hnode_t* node, uint16_t dest_id, hmsg_t* msg_req, hmsg_t* msg_rep,
              int timeout_ms) {
  return 0;
}
