#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <cmath>
#include <map>
#include <string>

#include "protocol.h"
#include <calcLib.h>

#ifdef DEBUG
#define DEBUG_PRINT(...) printf(__VA_ARGS__)
#else
#define DEBUG_PRINT(...)
#endif

#define MSG_SIZE sizeof(struct calcMessage)
#define PROTO_SIZE sizeof(struct calcProtocol)
#define TIMEOUT_SEC 10
#define CLEANUP_INTERVAL_SEC 1

struct Job
{
  uint32_t id;
  uint32_t arith;
  int32_t in1, in2, expected_int;
  double fl1, fl2, expected_fl;
  time_t timestamp;
};

std::string client_key(const sockaddr *addr, socklen_t addrlen)
{
  char host[NI_MAXHOST], serv[NI_MAXSERV];
  if (getnameinfo(addr, addrlen, host, sizeof(host), serv, sizeof(serv),
                  NI_NUMERICHOST | NI_NUMERICSERV) != 0)
  {
    return "unknown";
  }
  return std::string(host) + ":" + std::string(serv);
}

int32_t compute_int(uint32_t op, int32_t a, int32_t b)
{
  switch (op)
  {
  case 1:
    return a + b;
  case 2:
    return a - b;
  case 3:
    return a * b;
  case 4:
    return (b != 0) ? a / b : 0;
  default:
    return 0;
  }
}

double compute_float(uint32_t op, double a, double b)
{
  switch (op)
  {
  case 5:
    return a + b;
  case 6:
    return a - b;
  case 7:
    return a * b;
  case 8:
    return (b != 0.0) ? a / b : 0.0;
  default:
    return 0.0;
  }
}

std::string op_name(uint32_t op)
{
  switch (op)
  {
  case 1:
    return "add";
  case 2:
    return "sub";
  case 3:
    return "mul";
  case 4:
    return "div";
  case 5:
    return "fadd";
  case 6:
    return "fsub";
  case 7:
    return "fmul";
  case 8:
    return "fdiv";
  default:
    return "unknown";
  }
}

int main(int argc, char *argv[])
{
  if (argc != 2)
  {
    fprintf(stderr, "Usage: %s <IP:port>\n", argv[0]);
    return 1;
  }

  char *endpoint = argv[1];
  char *colon = strchr(endpoint, ':');
  if (!colon)
  {
    fprintf(stderr, "Invalid format. Use IP:port\n");
    return 1;
  }

  *colon = '\0';
  char *ip = endpoint;
  char *port_str = colon + 1;

  printf("Server listening on %s:%s\n", ip, port_str);

  struct addrinfo hints = {0}, *addr_list;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_DGRAM;
  hints.ai_protocol = IPPROTO_UDP;
  hints.ai_flags = AI_PASSIVE;

  int err = getaddrinfo(ip, port_str, &hints, &addr_list);
  if (err != 0)
  {
    fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(err));
    return 1;
  }

  int sockfd = -1;
  struct addrinfo *p;
  for (p = addr_list; p != NULL; p = p->ai_next)
  {
    sockfd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
    if (sockfd < 0)
      continue;

    int yes = 1;
    setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    if (bind(sockfd, p->ai_addr, p->ai_addrlen) == 0)
      break;

    close(sockfd);
    sockfd = -1;
  }

  freeaddrinfo(addr_list);
  if (sockfd < 0)
  {
    perror("bind");
    return 1;
  }

  initCalcLib();
  std::map<std::string, Job> jobs;

  while (true)
  {
    // Cleanup old jobs
    time_t now = time(NULL);
    for (auto it = jobs.begin(); it != jobs.end();)
    {
      if (now - it->second.timestamp > TIMEOUT_SEC)
        it = jobs.erase(it);
      else
        ++it;
    }

    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(sockfd, &rfds);
    struct timeval timeout = {CLEANUP_INTERVAL_SEC, 0};

    int sel = select(sockfd + 1, &rfds, NULL, NULL, &timeout);
    if (sel <= 0)
      continue;

    char buf[1024];
    sockaddr_storage client_addr;
    socklen_t client_len = sizeof(client_addr);
    ssize_t n = recvfrom(sockfd, buf, sizeof(buf), 0,
                         (sockaddr *)&client_addr, &client_len);
    if (n <= 0)
      continue;

    std::string key = client_key((sockaddr *)&client_addr, client_len);
    DEBUG_PRINT("Received %zd bytes from %s\n", n, key.c_str());

    if (n == MSG_SIZE)
    {
      struct calcMessage *req = (struct calcMessage *)buf;
      if (ntohs(req->type) == 22 && ntohs(req->protocol) == 17 &&
          ntohs(req->major_version) == 1 && ntohs(req->minor_version) == 0)
      {

        char *op_str = randomType();
        uint32_t arith;
        if (strcmp(op_str, "add") == 0)
          arith = 1;
        else if (strcmp(op_str, "sub") == 0)
          arith = 2;
        else if (strcmp(op_str, "mul") == 0)
          arith = 3;
        else if (strcmp(op_str, "div") == 0)
          arith = 4;
        else if (strcmp(op_str, "fadd") == 0)
          arith = 5;
        else if (strcmp(op_str, "fsub") == 0)
          arith = 6;
        else if (strcmp(op_str, "fmul") == 0)
          arith = 7;
        else
          arith = 8;

        uint32_t job_id = (uint32_t)rand();
        int32_t in1 = randomInt(), in2 = randomInt();
        double fl1 = randomFloat(), fl2 = randomFloat();
        int32_t res_i = 0;
        double res_f = 0;

        if (arith <= 4)
          res_i = compute_int(arith, in1, in2);
        else
          res_f = compute_float(arith, fl1, fl2);

        Job job = {job_id, arith, in1, in2, res_i, fl1, fl2, res_f, now};
        jobs[key] = job;

        struct calcProtocol proto = {0};
        proto.type = htons(1);
        proto.major_version = htons(1);
        proto.minor_version = htons(0);
        proto.id = htonl(job_id);
        proto.arith = htonl(arith);
        *(uint32_t *)&proto.inValue1 = htonl(in1);
        *(uint32_t *)&proto.inValue2 = htonl(in2);
        *(uint32_t *)&proto.inResult = htonl(res_i);
        proto.flValue1 = fl1;
        proto.flValue2 = fl2;
        proto.flResult = res_f;

        sendto(sockfd, &proto, PROTO_SIZE, 0,
               (sockaddr *)&client_addr, client_len);
        DEBUG_PRINT("Sent job to %s: %s\n", key.c_str(), op_name(arith).c_str());
      }
      else
      {
        struct calcMessage nok = {0};
        nok.type = htons(2);
        nok.message = htonl(2);
        nok.protocol = htons(17);
        nok.major_version = htons(1);
        nok.minor_version = htons(0);
        sendto(sockfd, &nok, MSG_SIZE, 0, (sockaddr *)&client_addr, client_len);
      }
    }
    else if (n == PROTO_SIZE)
    {
      struct calcProtocol *resp = (struct calcProtocol *)buf;
      uint32_t job_id = ntohl(resp->id);
      uint32_t arith = ntohl(resp->arith);
      int32_t res_i = ntohl(*(uint32_t *)&resp->inResult);
      double res_f = resp->flResult;

      auto it = jobs.find(key);
      struct calcMessage reply = {0};
      reply.type = htons(2);
      reply.protocol = htons(17);
      reply.major_version = htons(1);
      reply.minor_version = htons(0);

      if (it == jobs.end())
      {
        reply.message = htonl(2);
        sendto(sockfd, &reply, MSG_SIZE, 0,
               (sockaddr *)&client_addr, client_len);
        continue;
      }

      Job &job = it->second;
      bool correct = (arith <= 4)
                         ? (res_i == job.expected_int)
                         : (fabs(res_f - job.expected_fl) < 1e-9);

      reply.message = htonl(correct ? 1 : 2);
      sendto(sockfd, &reply, MSG_SIZE, 0,
             (sockaddr *)&client_addr, client_len);
      jobs.erase(it);
    }
    else
    {
      DEBUG_PRINT("Ignored invalid size %zd from %s\n", n, key.c_str());
    }
  }

  close(sockfd);
  return 0;
}
