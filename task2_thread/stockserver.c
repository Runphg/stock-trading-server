#include "csapp.h"
#define MAX_CLIENT 100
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
int stockId[99];
// sem_t mutex;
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
    FILE *fp = fopen("stock.txt", "w");
    if (fp == NULL)
    {
        printf("file open error\n");
        exit(1);
    }
    save_inorder(root, fp); // 중위 순회로 파일에 저장
    fclose(fp);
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
            if (sscanf(buf, "buy %d %d", &id, &n) != 2)
            {
                Rio_writen(connfd, "wrong command\n", MAXLINE);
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
                Rio_writen(connfd, "No such item\n", MAXLINE);
                continue;
            }
            P(&cur->w);
            if (cur->left_stock >= n)
            {
                cur->left_stock -= n;
                Rio_writen(connfd, "[buy] success\n", MAXLINE);
            }
            else
            {
                Rio_writen(connfd, "Not enough left stock\n", MAXLINE);
            }
            V(&cur->w);
        }
        else if (!strncmp(buf, "sell", 4))
        {
            int id, n;
            if (sscanf(buf, "sell %d %d", &id, &n) != 2)
            {
                Rio_writen(connfd, "wrong command\n", MAXLINE);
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
                Rio_writen(connfd, "No such item\n", MAXLINE);
                continue;
            }

            P(&cur->w);
            cur->left_stock += n;
            Rio_writen(connfd, "[sell] success\n", MAXLINE);
            V(&cur->w);
        }
        else if (!strcmp(buf, "exit\n"))
        {
            Rio_writen(connfd, "exit\n", MAXLINE);
            return 1;
        }
        else
        {
            Rio_writen(connfd, "wrong command\n", MAXLINE);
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
    while (fscanf(fp, "%d %d %d", &id, &stock, &price) != EOF)
    {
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