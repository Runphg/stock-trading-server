/*
 * stockclient.c - 명령어를 직접 입력하는 클라이언트
 * (CS:APP 교재의 echoclient.c를 바탕으로 작성)
 */
#include "csapp.h"

int main(int argc, char **argv)
{
    int clientfd;
    char *host, *port, buf[MAXLINE];
    rio_t rio;

    if (argc != 3) {
        fprintf(stderr, "usage: %s <host> <port>\n", argv[0]);
        exit(0);
    }
    host = argv[1];
    port = argv[2];

    clientfd = Open_clientfd(host, port);
    Rio_readinitb(&rio, clientfd);

    while (Fgets(buf, MAXLINE, stdin) != NULL) {
        Rio_writen(clientfd, buf, strlen(buf));
        // 서버는 응답을 항상 MAXLINE 바이트로 보내므로 한 줄이 아니라 MAXLINE 바이트를 읽는다.
        // (한 줄만 읽으면 show의 여러 줄 응답이 잘리고, 남은 바이트가 다음 응답에 섞인다)
        if (Rio_readnb(&rio, buf, MAXLINE) == 0)
            break;
        Fputs(buf, stdout);
        if (!strcmp(buf, "exit\n"))
            break;
    }
    Close(clientfd);
    exit(0);
}
