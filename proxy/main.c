#include "proxy.h"

static int parse_listen_port(int argc, char** argv, int* port)
{
    if (argc > 2)
        return -1;
    if (argc == 1)
    {
        *port = 80;
        return 0;
    }

    if (!argv[1][0] || strspn(argv[1], "0123456789") != strlen(argv[1]))
        return -1;
    errno = 0;
    char* end = NULL;
    long parsed = strtol(argv[1], &end, 10);
    if (errno || !end || *end || parsed < 1 || parsed > 65535)
        return -1;
    *port = (int)parsed;
    return 0;
}

int main(int argc, char** argv)
{
    int port;
    if (parse_listen_port(argc, argv, &port) != 0)
    {
        fprintf(stderr, "Usage: %s [port]\n", argv[0]);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);

    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0)
    {
        perror("socket");
        return 1;
    }

    int yes = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((unsigned short)port);

    if (bind(server, (struct sockaddr*)&addr, sizeof(addr)) < 0 ||
        listen(server, 128) < 0)
    {
        perror("bind/listen");
        close(server);
        return 1;
    }

    printf("Proxy listening on port %d\n", port);
    while (1)
    {
        int client = accept(server, NULL, NULL);
        if (client < 0)
        {
            if (errno == EINTR) continue;
            perror("accept");
            continue;
        }
        int* arg = malloc(sizeof(int));
        if (!arg)
        {
            close(client);
            continue;
        }
        *arg = client;

        pthread_t thread;
        if (pthread_create(&thread, NULL, handle_client, arg) == 0)
            pthread_detach(thread);
        else
        {
            close(client);
            free(arg);
        }
    }
}
