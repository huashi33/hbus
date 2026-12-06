#include "hmsg.h"
#include <stdlib.h>
#include <string.h>



hmsg_t* hmsg_alloc(size_t len){

  hmsg_t* msg = (hmsg_t*)malloc(sizeof(hmsg_t) + len);
  msg->magic = HMSG_MAGIC;
  msg->check = 0;
  msg->src_id = 0;
  msg->dest_id = 0;
  msg->len = len;
  return msg;
}
hmsg_t* hmsg_alloc1(void* d,size_t len){
  hmsg_t* msg = (hmsg_t*)malloc(sizeof(hmsg_t) + len);
  msg->magic = HMSG_MAGIC;
  msg->check = 0;
  msg->src_id = 0;
  msg->dest_id = 0;
  msg->len = len;
  memcpy(&msg->data, d, len);
  return msg;
}
hmsg_t* hmsg_push(hmsg_t* msg, const void* data, size_t len){
  if (!msg || !data || len == 0) {
    return NULL;
  }
  if (len > msg->len) {
    return NULL;
  }
  memcpy(&msg->data, data, len);
  return msg;
}
void hmsg_free(hmsg_t* msg){
  if (msg) {
    free(msg);
  }
}