#ifndef _HNODE_H_
#define _HNODE_H_
#include <stdatomic.h>
#include <stddef.h>

#include "hcore/hatomic.h"
#include "hcore/hds.h"
#include "hmsg.h"

typedef int (*hnode_subscrib_handler_t)(const hmsg_t* hmsg, void* p);
typedef struct hnode_suber_ {
  void* param;
  hnode_subscrib_handler_t h;
} hnode_suber_t;

typedef struct hnode_status_ {
  uint16_t node_id;
  uint16_t sub_msg_id_count;
  uint16_t sub_msg_id[];
} hnode_status_t;

typedef struct hnode_req_ctx_ hnode_req_ctx_t;
typedef struct hnode_ hnode_t;

int hnode_alloc(hnode_t** n, int node_id);
int hnode_free(hnode_t* n);
int hnode_publish(hnode_t* n, 
                  uint16_t msg_id, 
                  const void* d, 
                  uint32_t s,
                  uint16_t target_node_id,
                  uint32_t seq);
int hnode_subscribe(hnode_t* n,
                    uint16_t msg_id, 
                    hnode_subscrib_handler_t h,
                    void* p);
int hnode_request(hnode_t* n,
                  uint16_t msg_id,
                  uint16_t target_node_id,
                  hbuf_t* req,
                  hbuf_t* res,
                  int timeout);

#endif