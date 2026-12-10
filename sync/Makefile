TARGET_1 = queue-example
SRCS_1 = queue.c locks.c queue-example.c

TARGET_2 = queue-threads
SRCS_2 = queue.c locks.c queue-threads.c

TARGET_3 = queue-threads-run
SRCS_3 = queue.c locks.c queue-threads-run.c

CC=gcc
RM=rm
CFLAGS= -g -Wall
EXTRA_CFLAGS ?= -DUSE_MUTEX
LIBS=-lpthread
INCLUDE_DIR="."

all: ${TARGET_1} ${TARGET_2} ${TARGET_3}

${TARGET_1}: queue.h locks.h ${SRCS_1}
	${CC} ${CFLAGS} ${EXTRA_CFLAGS} -I${INCLUDE_DIR} ${SRCS_1} ${LIBS} -o ${TARGET_1}

${TARGET_2}: queue.h locks.h ${SRCS_2}
	${CC} ${CFLAGS} ${EXTRA_CFLAGS} -I${INCLUDE_DIR} ${SRCS_2} ${LIBS} -o ${TARGET_2}

${TARGET_3}: queue.h locks.h ${SRCS_3}
	${CC} ${CFLAGS} ${EXTRA_CFLAGS} -I${INCLUDE_DIR} ${SRCS_3} ${LIBS} -o ${TARGET_3}

clean:
	${RM} -f *.o ${TARGET_1} ${TARGET_2} ${TARGET_3}