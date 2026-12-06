#ifndef _HNODE_H_
#define _HNODE_H_
#include "hmsg.h"


#define HNRET_OK 0x00000000
#define HNRET_ERR_MSG 0x00000001
#define HNRET_ERR_GETSENDRQ 0x00000002
#define HNRET_ERR_GETSENDSHM 0x00000003

typedef struct hnode_ hnode_t;
typedef void (*hnrecv_t)(hnode_t *node,hmsg_t *msg);

hnode_t *hnalloc(uint16_t id);
void hnfree(hnode_t *node);
// flags: bit0: 1=enable recv_cb, 0=disable recv_cb
// flags: bit1: 1=thread,0=no thread
int hnrecv(hnode_t *node, size_t recv_buf_size, hnrecv_t recv_cb,   int flags);
int hnsend(hnode_t *node, uint16_t dest_id, hmsg_t *msg);




int hnrequest(hnode_t *node, uint16_t dest_id, hmsg_t *msg_req, hmsg_t *msg_rep, int timeout_ms);
#endif




