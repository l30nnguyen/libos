/* Linux network headers for lnwk.h. */
#ifndef LNWK_PORT_H
#define LNWK_PORT_H

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <netinet/tcp.h>

#define LNWK_HAS_IPV6	1
#define LNWK_IPC_UNIX	1	/* lnwk_ipc_* use unix sockets (files) */

#endif
