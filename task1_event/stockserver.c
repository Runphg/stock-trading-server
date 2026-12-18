#include "csapp.h"
#define MAX_STOCK 98 // stockId 배열 크기 99에서 끝 표시(0) 한 칸을 뺀 값
struct item
{
    int ID;
    int left_stock;
    int price;
    int readcnt;
    struct item *left;
    struct item *right;
};
struct item *root = NULL;
int stockId[MAX_STOCK + 1];
int byte_cnt = 0;

// 응답은 항상 MAXLINE 바이트로 보낸다 (클라이언트가 MAXLINE 바이트씩 읽음).
// 짧은 문자열을 그대로 MAXLINE 길이로 보내면 문자열 뒤의 메모리까지 읽게 되므로,
// 0으로 채운 버퍼에 복사한 뒤 보낸다.
void send_reply(int connfd, const char *msg)
{
    char reply[MAXLINE] = "";
    snprintf(reply, sizeof(reply), "%s", msg);
    Rio_writen(connfd, reply, MAXLINE);
}
typedef struct
{
    int maxfd;
    fd_set read_set;  // 읽기 가능한 파일 디스크립터 집합
    fd_set ready_set; // "현재 읽기" 가능한 파일 디스크립터 집합
    // fd_set: fd를 관리하기 위해 디자인 된 구조체
    // 배열 형태로 0번 인덱스부터 fd 0을 매핑하고 있음
    int nready;
    int maxi;
    int clientfd[FD_SETSIZE];
    rio_t clientrio[FD_SETSIZE]; // 각 클라이언트 소켓에 대한 rio_t 구조체 배열
} pool;
void init_pool(int listenfd, pool *p)
{
    int i;
    p->maxi = -1; // 현재 최대 인덱스 초기화
    for (i = 0; i < FD_SETSIZE; i++)
    {
        p->clientfd[i] = -1; // 모든 클라이언트 소켓을 -1로 초기화
    }
    p->maxfd = listenfd;            // 최대 파일 디스크립터를 listenfd로 설정
    FD_ZERO(&p->read_set);          // 읽기 가능한 파일 디스크립터 집합 초기화
    FD_SET(listenfd, &p->read_set); // listenfd를 읽기 집합에 추가
}
void add_client(int connfd, pool *p)
{
    int i;
    p->nready--; // 현재 읽기 가능한 파일 디스크립터 수 감소
    for (i = 0; i < FD_SETSIZE; i++)
    {
        if (p->clientfd[i] < 0) // 빈 슬롯을 찾음
        {
            p->clientfd[i] = connfd;                 // 클라이언트 소켓을 슬롯에 추가
            Rio_readinitb(&p->clientrio[i], connfd); // rio_t 구조체 초기화
            FD_SET(connfd, &p->read_set);            // 읽기 집합에 추가
            if (connfd > p->maxfd)                   // 최대 파일 디스크립터 업데이트
                p->maxfd = connfd;
            if (i > p->maxi) // 최대 인덱스 업데이트
                p->maxi = i;
            break;
        }
    }
    if (i == FD_SETSIZE) // 빈 슬롯이 없으면 에러
    {
        app_error("add_client error: Too many clients");
    }
}
void insert_item(struct item *new) // ID 기준으로 정렬
{
    if (root == NULL)
    {
        root = new;
        return;
    }
    struct item *cur = root;
    while (1)
    {
        if (new->ID < cur->ID)
        {
            if (cur->left == NULL)
            {
                cur->left = new;
                return;
            }
            cur = cur->left;
        }
        else
        {
            if (cur->right == NULL)
            {
                cur->right = new;
                return;
            }
            cur = cur->right;
        }
    }
}
void open_file()
{
    FILE *fp = fopen("stock.txt", "r");
    if (fp == NULL)
    {
        printf("file open error\n");
        exit(1);
    }

    int id, stock, price;
    int idx = 0;
    // 세 값을 모두 읽은 줄만 처리한다 (형식이 틀린 줄에서 멈추지 않고 도는 문제 방지)
    while (fscanf(fp, "%d %d %d", &id, &stock, &price) == 3)
    {
        if (idx >= MAX_STOCK)
        {
            printf("stock.txt: %d개를 넘는 종목은 무시합니다\n", MAX_STOCK);
            break;
        }
        struct item *new = (struct item *)Malloc(sizeof(struct item));
        new->ID = id;
        new->left_stock = stock;
        new->price = price;
        new->readcnt = 0;
        new->left = new->right = NULL;
        stockId[idx++] = id;
        insert_item(new);
    }
    stockId[idx] = 0;

    fclose(fp);
}
int all_client_closed(pool *p)
{
    for (int i = 0; i <= p->maxi; i++)
    {
        if (p->clientfd[i] != -1)
            return 0; // 아직 살아있는 클라이언트 존재
    }
    return 1;
}
void save_inorder(struct item *node, FILE *fp)
{
    if (!node)
        return;
    save_inorder(node->left, fp);
    fprintf(fp, "%d %d %d\n", node->ID, node->left_stock, node->price);
    save_inorder(node->right, fp);
}
void save_file()
{
    FILE *fp = fopen("stock.txt", "w");
    if (fp == NULL)
    {
        printf("file open error\n");
        exit(1);
    }
    save_inorder(root, fp);
    fclose(fp);
    printf("file saved\n");
}
void sigint_handler(int sig)
{
    save_file();
    exit(0);
}
void check_clients(pool *p)
{
    int i, connfd, n;
    char buf[MAXLINE];
    rio_t *rio;
    for (i = 0; (i <= p->maxi) && (p->nready > 0); i++)
    {
        connfd = p->clientfd[i];
        // 구조체를 복사하지 않고 가리킨다. 복사본에 읽어 둔 데이터는 함수가 끝나면 사라지기 때문
        rio = &p->clientrio[i];
        if ((connfd > 0) && (FD_ISSET(connfd, &p->ready_set))) // 읽기 가능한 소켓인지 확인
        {
            p->nready--;                                     // 읽기 가능한 소켓이 발견되면 nready 감소
            // 한 번에 여러 줄이 도착하면 rio 버퍼에 남은 줄까지 모두 처리한다.
            // 소켓에서는 이미 읽어 왔기 때문에 select()가 다시 알려 주지 않는다.
            do
            {
                if ((n = Rio_readlineb(rio, buf, MAXLINE)) != 0) // 클라이언트로부터 데이터 읽기
                {
                    byte_cnt += n;
                    printf("Server received %d (%d total) bytes on fd %d\n", n, byte_cnt, connfd);
                    if (!strcmp(buf, "show\n"))
                    {
                        int idx = 0;
                        char ret[MAXLINE] = "";
                        while (stockId[idx] != 0)
                        {
                            struct item *cur = root;
                            while (cur)
                            {
                                if (cur->ID == stockId[idx])
                                    break;
                                else if (cur->ID < stockId[idx])
                                    cur = cur->right;
                                else
                                    cur = cur->left;
                            }
                            if (!cur)
                                break;

                            char tmp[64]; // 한 줄 정보 (ID stock price\n)를 문자열로 만들기 위한 임시 버퍼 (64는 넉넉한 값)
                            snprintf(tmp, sizeof(tmp), "%d %d %d\n", cur->ID, cur->left_stock, cur->price);
                            if (strlen(ret) + strlen(tmp) >= MAXLINE)
                                break;
                            strcat(ret, tmp);
                            idx++;
                        }
                        Rio_writen(connfd, ret, MAXLINE);
                    }
                    else if (!strncmp(buf, "buy", 3))
                    {
                        int id, n, argnum;
                        argnum = sscanf(buf, "buy %d %d", &id, &n);
                        if (argnum != 2 || n <= 0) // 수량이 0 이하면 잘못된 명령
                        {
                            send_reply(connfd, "wrong command\n");
                            continue;
                        }
                        struct item *cur = root;
                        while (cur != NULL)
                        {
                            if (cur->ID == id)
                                break;
                            else if (cur->ID > id)
                                cur = cur->left;
                            else
                                cur = cur->right;
                        }
                        if (cur == NULL)
                        {
                            send_reply(connfd, "No such item\n");
                        }
                        else if (cur->left_stock >= n)
                        {
                            cur->left_stock -= n;
                            send_reply(connfd, "[buy] success\n");
                        }
                        else
                        {
                            send_reply(connfd, "Not enough left stock\n");
                        }
                    }
                    else if (!strncmp(buf, "sell", 4))
                    {
                        int id, n, argnum;
                        argnum = sscanf(buf, "sell %d %d", &id, &n);
                        if (argnum != 2 || n <= 0) // 수량이 0 이하면 잘못된 명령
                        {
                            send_reply(connfd, "wrong command\n");
                            continue;
                        }
                        struct item *cur = root;
                        while (cur != NULL)
                        {
                            if (cur->ID == id)
                                break;
                            else if (cur->ID > id)
                                cur = cur->left;
                            else
                                cur = cur->right;
                        }
                        if (cur == NULL)
                        {
                            send_reply(connfd, "No such item\n");
                        }
                        else
                        {
                            cur->left_stock += n;
                            send_reply(connfd, "[sell] success\n");
                        }
                    }
                    else if (!strcmp(buf, "exit\n"))
                    {
                        send_reply(connfd, "exit\n");
                        Close(connfd);
                        FD_CLR(connfd, &p->read_set);
                        p->clientfd[i] = -1;
                    }
                    else
                    {
                        send_reply(connfd, "wrong command\n");
                    }
                }
                else // 클라이언트가 연결을 종료한 경우
                {
                    Close(connfd);                // 소켓 닫기
                    FD_CLR(connfd, &p->read_set); // 읽기 집합에서 제거
                    p->clientfd[i] = -1;          // 클라이언트 소켓을 -1로 설정
                }
            } while (p->clientfd[i] != -1 && rio->rio_cnt > 0);
        }
    }
}
int main(int argc, char **argv) // argc (argument count)명령어 줄에서 전달된 인자의 개수, argv (argument vector) 인자들을 담고 있는 문자열 포인터 배열
{                               // 인자에서 이중 포인터가 필요한 이유는 예를들어 argv[0]는 문자열, argv[0][1]은 문자열의 첫번째 문자를 가리키기 때문
    int listenfd, connfd;
    socklen_t clientlen;
    struct sockaddr_storage clientaddr; /* Enough space for any address */ // line:netp:echoserveri:sockaddrstorage
    static pool pool;
    char client_hostname[MAXLINE], client_port[MAXLINE];
    if (argc != 2)
    {
        fprintf(stderr, "usage: %s <port>\n", argv[0]);
        exit(0);
    }
    open_file();
    listenfd = Open_listenfd(argv[1]); // 내부적으로 소켓생성, 바인딩, 리스닝을 수행하는 함수, 서버 소켓을 열어서 리스닝 상태로 만드는 초기 설정만 담당.
    init_pool(listenfd, &pool);        // 초기화 함수로, listenfd와 pool 구조체를 인자로 받아 초기화 작업을 수행한다.
    Signal(SIGINT, sigint_handler);
    while (1)
    {
        pool.ready_set = pool.read_set; // read_set으로 ready_set을 초기화
        pool.nready = select(pool.maxfd + 1, &pool.ready_set, NULL, NULL, NULL);
        // select: 어느 소켓의 fd에 read, write, exception이 발생했는지 확인하는 함수 & 액티브한 디스크립터의 개수를 반환
        // fd_set을 전달하여 호출하면 변화가 발생한(입력 받은 데이터가 존대하거나 출력이 가능한 상황 등) 소켓의 디스크립터만 1로 설정
        // fd_set에 대한 주소값을 전달하고 각 액션에 대한 결과를 적용하기 때문에 원본의 복사본을 전달해야 함
        // select()는 이벤트가 발생했음을 탐지하지만,
        // 그 이후 loop에서 하나씩 처리하는 동안 다른 이벤트는 대기 상태로 남음
        // 그러므로 CPU - intensive한 처리가 loop에 길게 있다면,
        // 동시성 효과가 떨어지고 실제 block처럼 작동할 수 있음
        if (FD_ISSET(listenfd, &pool.ready_set)) // ready_set에 listenfd가 있다면, 즉 listenfd에 이벤트 발생했다면
        {
            clientlen = sizeof(struct sockaddr_storage);
            connfd = Accept(listenfd, (SA *)&clientaddr, &clientlen); // Accept() 함수는 클라이언트의 연결 요청을 수락하고 새로운 소켓을 반환한다.
            Getnameinfo((SA *)&clientaddr, clientlen, client_hostname, MAXLINE,
                        client_port, MAXLINE, 0);
            printf("Connected to (%s, %s)\n", client_hostname, client_port);
            add_client(connfd, &pool);
        }
        check_clients(&pool); // 클라이언트 소켓을 확인하고, 읽기 가능한 소켓이 있는지 확인한다.
        // 모든 클라이언트가 종료되면 파일 저장
        if (all_client_closed(&pool))
        {
            save_file();
        }
    }
    exit(0);
}