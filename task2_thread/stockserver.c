#include "csapp.h"
#define MAX_CLIENT 100
#define MAX_STOCK 98 // stockId 배열 크기 99에서 끝 표시(0) 한 칸을 뺀 값
struct item
{
    int ID;
    int left_stock;
    int price;
    int readcnt;
    sem_t mutex; // readcnt 보호용
    sem_t w;     // writer lock
    struct item *left;
    struct item *right;
};
struct item *root = NULL;
int stockId[MAX_STOCK + 1];
sem_t file_mutex; // stock.txt 저장은 한 번에 한 스레드만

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
    int *buf;
    int n;
    int front;
    int rear;
    sem_t mutex;
    sem_t slots;
    sem_t items;
} sbuf_t;
sbuf_t sbuf;

void sbuf_init(sbuf_t *sp, int n)
{
    sp->buf = Calloc(n, sizeof(int));
    sp->n = n;
    sp->front = sp->rear = 0;
    Sem_init(&sp->mutex, 0, 1);
    Sem_init(&sp->slots, 0, n);
    Sem_init(&sp->items, 0, 0);
}
void sbuf_insert(sbuf_t *sp, int item)
{
    P(&sp->slots);
    P(&sp->mutex);
    sp->buf[(++sp->rear) % (sp->n)] = item;
    V(&sp->mutex);
    V(&sp->items);
}
int sbuf_remove(sbuf_t *sp)
{
    int item;
    P(&sp->items);
    P(&sp->mutex);
    item = sp->buf[(++sp->front) % (sp->n)];
    V(&sp->mutex);
    V(&sp->slots);
    return item;
}
void reader_lock(struct item *cur)
{
    P(&cur->mutex);
    cur->readcnt++;
    if (cur->readcnt == 1)
        P(&cur->w);
    V(&cur->mutex);
}
void reader_unlock(struct item *cur)
{
    P(&cur->mutex);
    cur->readcnt--;
    if (cur->readcnt == 0)
        V(&cur->w);
    V(&cur->mutex);
}

void save_inorder(struct item *node, FILE *fp)
{
    if (!node)
        return;
    save_inorder(node->left, fp);
    reader_lock(node); // readcnt ++
    fprintf(fp, "%d %d %d\n", node->ID, node->left_stock, node->price);
    reader_unlock(node); // readcnt --
    save_inorder(node->right, fp);
}
void save_file() // 1. 프로그램 종료 시 호출되어 파일에 저장 2. 클라이언트 연결이 끊어질 때마다 호출되어 파일에 저장
{
    // 여러 스레드가 동시에 같은 파일을 열어 쓰면 내용이 섞이므로 한 번에 하나씩 저장한다.
    P(&file_mutex);
    FILE *fp = fopen("stock.txt", "w");
    if (fp == NULL)
    {
        printf("file open error\n");
        exit(1);
    }
    save_inorder(root, fp); // 중위 순회로 파일에 저장
    fclose(fp);
    V(&file_mutex);
    printf("file saved\n");
}
void sigint_handler(int sig)
{
    save_file(); // 프로그램 종료 시 파일 저장
    exit(0);
}

int service2client(int connfd)
{
    rio_t rio;
    Rio_readinitb(&rio, connfd);
    char buf[MAXLINE];
    int n;

    while ((n = Rio_readlineb(&rio, buf, MAXLINE)) != 0) // 클라이언트가 명령어 입력, exit 명령어 입력 시 종료
    {
        // P(&mutex);
        printf("Server received %d bytes on fd %d\n", n, connfd);
        // V(&mutex);
        if (!strcmp(buf, "show\n"))
        {
            char response[MAXLINE] = "";
            int offset = 0;

            for (int idx = 0; stockId[idx] != 0; idx++)
            {
                struct item *cur = root;

                while (cur)
                {
                    if (stockId[idx] == cur->ID)
                        break;
                    else if (stockId[idx] < cur->ID)
                        cur = cur->left;
                    else
                        cur = cur->right;
                }

                if (!cur)
                    continue;

                reader_lock(cur);
                int written = snprintf(response + offset, sizeof(response) - offset,
                                       "%d %d %d\n", cur->ID, cur->left_stock, cur->price);
                reader_unlock(cur);

                if (written < 0 || written >= sizeof(response) - offset)
                {
                    fprintf(stderr, "[WARN] show: response buffer overflow\n");
                    break;
                }

                offset += written;
            }
            Rio_writen(connfd, response, MAXLINE);
        }
        else if (!strncmp(buf, "buy", 3))
        {
            int id, n;
            if (sscanf(buf, "buy %d %d", &id, &n) != 2 || n <= 0) // 수량이 0 이하면 잘못된 명령
            {
                send_reply(connfd, "wrong command\n");
                continue;
            }
            struct item *cur = root;
            while (cur)
            {
                if (cur->ID == id)
                    break;
                else if (cur->ID > id)
                    cur = cur->left;
                else
                    cur = cur->right;
            }
            if (!cur)
            {
                send_reply(connfd, "No such item\n");
                continue;
            }
            // 잠금은 재고를 바꾸는 동안에만 쥐고, 느린 네트워크 전송은 잠금을 푼 뒤에 한다.
            int ok;
            P(&cur->w);
            ok = (cur->left_stock >= n);
            if (ok)
                cur->left_stock -= n;
            V(&cur->w);
            send_reply(connfd, ok ? "[buy] success\n" : "Not enough left stock\n");
        }
        else if (!strncmp(buf, "sell", 4))
        {
            int id, n;
            if (sscanf(buf, "sell %d %d", &id, &n) != 2 || n <= 0) // 수량이 0 이하면 잘못된 명령
            {
                send_reply(connfd, "wrong command\n");
                continue;
            }

            struct item *cur = root;
            while (cur)
            {
                if (cur->ID == id)
                    break;
                else if (cur->ID > id)
                    cur = cur->left;
                else
                    cur = cur->right;
            }

            if (!cur)
            {
                send_reply(connfd, "No such item\n");
                continue;
            }

            P(&cur->w);
            cur->left_stock += n;
            V(&cur->w);
            send_reply(connfd, "[sell] success\n");
        }
        else if (!strcmp(buf, "exit\n"))
        {
            send_reply(connfd, "exit\n");
            return 1;
        }
        else
        {
            send_reply(connfd, "wrong command\n");
            continue;
        }
    }
    return 0;
}

void insert_item(struct item *new)
{
    if (!root)
    {
        root = new;
        return;
    }
    struct item *cur = root;
    while (1)
    {
        if (new->ID < cur->ID)
        {
            if (!cur->left)
            {
                cur->left = new;
                return;
            }
            cur = cur->left;
        }
        else
        {
            if (!cur->right)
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
        sem_init(&new->mutex, 0, 1); // 노드마다 lock있음!!!!
        sem_init(&new->w, 0, 1);
        stockId[idx++] = id;
        insert_item(new);
    }
    stockId[idx] = 0;
    fclose(fp);
}
void *thread(void *vargp)
{
    Pthread_detach(pthread_self());
    // Ctrl+C(SIGINT)는 메인 스레드만 받게 한다. 작업 스레드가 파일 잠금을 쥔 채
    // 신호 처리기에서 같은 잠금을 다시 기다리면 멈추기 때문이다.
    sigset_t mask;
    Sigemptyset(&mask);
    Sigaddset(&mask, SIGINT);
    pthread_sigmask(SIG_BLOCK, &mask, NULL);
    while (1)
    {
        int connfd = sbuf_remove(&sbuf); // 버퍼에서 연결 소켓을 가져옴
        service2client(connfd);          // 클라이언트와 소켓 연결 후 명령어 수행
        Close(connfd);                   // 클라이언트와 소켓 연결 끊기
        save_file();                     // 클라이언트 연결이 끊어진 후 파일 저장
    }
}
int main(int argc, char **argv)
{
    Sem_init(&file_mutex, 0, 1);
    Signal(SIGINT, sigint_handler);
    int listenfd, connfd;
    socklen_t clientlen;
    struct sockaddr_storage clientaddr;
    pthread_t tid;
    char client_hostname[MAXLINE], client_port[MAXLINE];
    if (argc != 2)
    {
        fprintf(stderr, "usage: %s <port>\n", argv[0]);
        exit(0);
    }
    open_file();
    listenfd = Open_listenfd(argv[1]);
    sbuf_init(&sbuf, MAX_CLIENT);
    for (int i = 0; i < MAX_CLIENT; i++)
        pthread_create(&tid, NULL, thread, NULL);
    while (1)
    {
        clientlen = sizeof(struct sockaddr_storage);
        connfd = Accept(listenfd, (SA *)&clientaddr, &clientlen);
        Getnameinfo((SA *)&clientaddr, clientlen, client_hostname, MAXLINE,
                    client_port, MAXLINE, 0);
        printf("Connected to (%s, %s)\n", client_hostname, client_port);
        sbuf_insert(&sbuf, connfd);
    }
    exit(0);
}