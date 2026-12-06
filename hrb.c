#include "hrb.h"
#include <string.h>
#include "htool.h"

#define HRB_MIN(a,b) ((a)<(b)?(a):(b))
#define HRB_FREE_SIZE(rb) ((rb)->cap - ((rb)->head - (rb)->tail))
#define HRB_USED_SIZE(rb) ((rb)->head - (rb)->tail)

hrb_t* hrb_init(void *buf, size_t whole_size,size_t tag, int flag){
  hrb_t *rb = (hrb_t*)buf;
  rb->head = 0;
  rb->tail = 0;
  rb->tag = tag;
  rb->cap = whole_size - sizeof(hrb_t);
  if(flag==0){
    pthread_mutexattr_t mattr;
    pthread_mutexattr_init(&mattr);
    pthread_mutexattr_setpshared(&mattr,PTHREAD_PROCESS_SHARED);
    pthread_mutex_init(&rb->mutex,&mattr);
    pthread_mutexattr_destroy(&mattr);

    pthread_condattr_t cattr;
    pthread_condattr_init(&cattr);
    pthread_condattr_setpshared(&cattr,PTHREAD_PROCESS_SHARED);
    pthread_cond_init(&rb->cond,&cattr);
    pthread_condattr_destroy(&cattr);
  }else{
    pthread_mutex_init(&rb->mutex,NULL);
    pthread_cond_init(&rb->cond,NULL);
  }

  return rb;
}

void hrb_destroy(hrb_t *rb){
  if(rb){
    pthread_mutex_destroy(&rb->mutex);
    pthread_cond_destroy(&rb->cond);
  }
}

size_t hrb_whole_size(size_t cap){
  return sizeof(hrb_t)+cap;
}
int hrb_push(hrb_t *rb, const void *data, size_t len){
  if(len>rb->cap){
    return HRB_ERR_SPACE_NOT_ENOUGH;
  }
  pthread_mutex_lock(&rb->mutex);
  size_t free_size = HRB_FREE_SIZE(rb);
  if(len>free_size){
    pthread_mutex_unlock(&rb->mutex);
    return HRB_ERR_SPACE_NOT_ENOUGH;
  }
  size_t head = rb->head & (rb->cap - 1);
  size_t l = HRB_MIN(rb->cap - head, len);
  memcpy(rb->buf + head, data, l);
  if(l < len) {
    memcpy(rb->buf, (const uint8_t *)data + l, len - l);
  }
  
  rb->head += len;
  
  pthread_cond_signal(&rb->cond);
  pthread_mutex_unlock(&rb->mutex);
  return HRB_OK;
}

 #include <immintrin.h> 
int hrb_pop_wait(hrb_t *rb, void *data, size_t len){
  // 新增：加锁前先自旋等数据，最多 HRB_SPIN_US 微秒
  int64_t deadline = time_now_us() + 70;
  while (__atomic_load_n(&rb->head, __ATOMIC_RELAXED) - rb->tail < len
          && time_now_us() < deadline) {
    _mm_pause();
  }

  pthread_mutex_lock(&rb->mutex);
  while(HRB_USED_SIZE(rb) < len){
    pthread_cond_wait(&rb->cond,&rb->mutex);
  }
  size_t tail = rb->tail & (rb->cap - 1);
  size_t l = HRB_MIN(rb->cap - tail, len);
  memcpy(data, rb->buf + tail, l);
  if(l < len) {
    memcpy((uint8_t *)data + l, rb->buf, len - l);
  }

  rb->tail += len;
  pthread_mutex_unlock(&rb->mutex);
  return HRB_OK;
}


int hrb_pop(hrb_t *rb, void *data, size_t len){
  pthread_mutex_lock(&rb->mutex);
  if(HRB_USED_SIZE(rb) < len){
    pthread_mutex_unlock(&rb->mutex);
    return HRB_ERR_SPACE_NOT_ENOUGH;
  }
  size_t tail = rb->tail & (rb->cap - 1);
  size_t l = HRB_MIN(rb->cap - tail, len);
  memcpy(data, rb->buf + tail, l);
  if(l < len) {
    memcpy((uint8_t *)data + l, rb->buf, len - l);
  }

  rb->tail += len;
  pthread_mutex_unlock(&rb->mutex);
  return HRB_OK;
}
size_t hrb_size(hrb_t *rb){
  pthread_mutex_lock(&rb->mutex);
  size_t size = HRB_USED_SIZE(rb);
  pthread_mutex_unlock(&rb->mutex);
  return size;
}

