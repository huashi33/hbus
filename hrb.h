#ifndef _HRB_H_
#define _HRB_H_
#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
#include <unistd.h>


#define HRB_OK 0
#define HRB_ERR_SPACE_NOT_ENOUGH 1

typedef struct hrb_{
  size_t head;
  size_t tail;
  size_t cap;
  size_t tag;
  pthread_mutex_t mutex;
  pthread_cond_t cond;

  uint8_t buf[];
} hrb_t;





// flag=0 :inter process; flag=1:inter thread
// whole_size = sizeof(hrb_t)+ 2^n
hrb_t* hrb_init(void *buf, size_t whole_size,size_t tag,int flag);
void hrb_destroy(hrb_t *rb);
size_t hrb_whole_size(size_t cap);

int hrb_push(hrb_t *rb, const void *data, size_t len);
int hrb_pop_wait(hrb_t *rb, void *data, size_t len);// blocking read
int hrb_pop(hrb_t *rb, void *data, size_t len);// non-blocking read
size_t hrb_size(hrb_t *rb);








#endif