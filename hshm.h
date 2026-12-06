#ifndef __HSHM_H__
#define __HSHM_H__
#include <stdint.h>
#include <stddef.h>

#define HSHM_FLAG_ATTACH 0x00
#define HSHM_FLAG_CREATE 0x01


typedef struct hshm_ hshm_t;
hshm_t* hshm_open(const char *name, size_t size,int flag);
int hshm_close(hshm_t *shm);

void* hshm_addr(hshm_t *shm);



#endif // __HSHM_H__