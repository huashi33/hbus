gcc -Wall -Wextra -g -O2 -fPIC -shared \
  hnode.c hmsg.c hrb.c hshm.c \
  -lpthread \
  -o libhbus.so 

gcc echosvr.c -o echosvr -L. -lpthread -lhbus
gcc echocli.c -o echocli -L. -lpthread -lhbus