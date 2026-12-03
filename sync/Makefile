TARGET_1 = list-spin
TARGET_2 = list-mutex
TARGET_3 = list-rw
STATS_1 = list-stats-spin
STATS_2 = list-stats-mutex
STATS_3 = list-stats-rw

SRCS = queue.c queue-threads.c
SRCS_STATS = queue.c queue-threads-run.c

CC=gcc
RM=rm
CFLAGS= -g -Wall -O2
LIBS=-lpthread
INCLUDE_DIR="."

all: ${TARGET_1} ${TARGET_2} ${TARGET_3} ${STATS_1} ${STATS_2} ${STATS_3}

${TARGET_1}: queue.h ${SRCS}
	${CC} ${CFLAGS} -DSYNC_SPIN -I${INCLUDE_DIR} ${SRCS} ${LIBS} -o ${TARGET_1}

${TARGET_2}: queue.h ${SRCS}
	${CC} ${CFLAGS} -DSYNC_MUTEX -I${INCLUDE_DIR} ${SRCS} ${LIBS} -o ${TARGET_2}

${TARGET_3}: queue.h ${SRCS}
	${CC} ${CFLAGS} -DSYNC_RW -I${INCLUDE_DIR} ${SRCS} ${LIBS} -o ${TARGET_3}

${STATS_1}: queue.h ${SRCS_STATS}
	${CC} ${CFLAGS} -DSYNC_SPIN -I${INCLUDE_DIR} ${SRCS_STATS} ${LIBS} -o ${STATS_1}

${STATS_2}: queue.h ${SRCS_STATS}
	${CC} ${CFLAGS} -DSYNC_MUTEX -I${INCLUDE_DIR} ${SRCS_STATS} ${LIBS} -o ${STATS_2}

${STATS_3}: queue.h ${SRCS_STATS}
	${CC} ${CFLAGS} -DSYNC_RW -I${INCLUDE_DIR} ${SRCS_STATS} ${LIBS} -o ${STATS_3}

clean:
	${RM} -f *.o ${TARGET_1} ${TARGET_2} ${TARGET_3} ${STATS_1} ${STATS_2} ${STATS_3}