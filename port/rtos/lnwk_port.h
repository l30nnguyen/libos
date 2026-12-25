/* lwIP network headers for lnwk.h (BSD socket API, LWIP_SOCKET). */
#ifndef LNWK_PORT_H
#define LNWK_PORT_H

#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"

#if LWIP_IPV6
#define LNWK_HAS_IPV6	1
#else
#define LNWK_HAS_IPV6	0
#endif

#define LNWK_IPC_UNIX	0	/* lnwk_ipc_* use TCP on 127.0.0.1 */

#endif
