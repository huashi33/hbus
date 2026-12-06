#include "hshm.h"
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
typedef struct hshm_ {
  int fd;
  void *addr;
  size_t size;
  char name[64];
} hshm_t;


hshm_t* hshm_open(const char *name, size_t size,int flag){
  hshm_t *shm = (hshm_t*)malloc(sizeof(hshm_t));
  strncpy(shm->name, name, sizeof(shm->name) - 1);
  shm->name[sizeof(shm->name) - 1] = '\0';
  if(HSHM_FLAG_CREATE == flag){
    // create
    shm->fd = shm_open(name, O_CREAT | O_RDWR, 0666);
    if (shm->fd == -1) {
      free(shm);
      perror("shm_open");
      return NULL;
    }
    if (ftruncate(shm->fd, size) == -1) {
        perror("ftruncate");
        hshm_close(shm);
        return NULL;
    }
    shm->addr = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, shm->fd, 0);
    if (shm->addr == MAP_FAILED) {
        perror("mmap");
        hshm_close(shm);
        return NULL;
    }
    shm->size = size;
  }
  else{
    // attach
    shm->fd = shm_open(name, O_RDWR, 0);
    if (shm->fd == -1) {
      free(shm);
      return NULL;
    }
    struct stat st;
    if (fstat(shm->fd, &st) == -1) {
        perror("fstat");
        hshm_close(shm);
        return NULL;
    }
    size = st.st_size;
    shm->addr = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, shm->fd, 0);
    if (shm->addr == MAP_FAILED) {
        perror("mmap");
        hshm_close(shm);
        return NULL;
    }
    shm->size = size;
  }

  return shm;
}
int hshm_close(hshm_t *shm){
  if(shm){
    // shm_close(shm->fd);
    
    shm_unlink(shm->name);
    free(shm);
  }
  return 0;
}

void* hshm_addr(hshm_t* shm) { return shm->addr; }
