#ifndef _HMSG_H_
#define _HMSG_H_

#include <stdint.h>
#include <stddef.h>

typedef struct hmsg_{
  uint16_t magic;
  uint16_t check;
  uint16_t src_id;
  uint16_t dest_id;
  uint32_t len;
  uint32_t cap;
  int64_t  ts[8];


  uint8_t data[];
} hmsg_t;

#define HMSG_HEAD_SIZE (sizeof(hmsg_t))
#define HMSG_WHOLE_SIZE(msg) (sizeof(hmsg_t) + (msg)->len)

#define HMSG_MAGIC 0xaa55


hmsg_t* hmsg_alloc(size_t len);
hmsg_t* hmsg_alloc1(void*d,size_t len);
hmsg_t* hmsg_push(hmsg_t* msg, const void* data, size_t len);
void hmsg_free(hmsg_t* msg);




#endif