/**
 * @file netdb.h
 * @brief Address lists for client and passive sockets.
 */

#ifndef MINIOS_USER_NETDB_H
#define MINIOS_USER_NETDB_H
#include "user/include/protocol-entry.h"
#include "user/include/service-entry.h"
#include "user/include/sys/socket.h"

#define AI_PASSIVE 1
#define AI_CANONNAME 2
#define AI_NUMERICHOST 4
#define AI_V4MAPPED 8
#define AI_ALL 16
#define AI_NUMERICSERV 0x400
#define NI_NUMERICHOST 1
#define NI_NUMERICSERV 2
#define NI_NOFQDN 4
#define NI_NAMEREQD 8
#define NI_DGRAM 16
#define NI_MAXHOST 1025
#define NI_MAXSERV 32
#define EAI_BADFLAGS (-1)
#define EAI_NONAME (-2)
#define EAI_AGAIN (-3)
#define EAI_FAIL (-4)
#define EAI_FAMILY (-6)
#define EAI_SOCKTYPE (-7)
#define EAI_SERVICE (-8)
#define EAI_MEMORY (-10)
#define EAI_SYSTEM (-11)
#define EAI_OVERFLOW (-12)

struct addrinfo {
    /**
     * @brief Options controlling address resolution.
     */
    int ai_flags;

    /**
     * @brief Address family of the endpoint.
     */
    int ai_family;

    /**
     * @brief Socket semantics such as stream or datagram.
     */
    int ai_socktype;

    /**
     * @brief Transport protocol number.
     */
    int ai_protocol;

    /**
     * @brief Socket address length in bytes.
     */
    socklen_t ai_addrlen;

    /**
     * @brief Address owned by the result chain.
     */
    struct sockaddr* ai_addr;

    /**
     * @brief Optional canonical host name.
     */
    char* ai_canonname;

    /**
     * @brief Next address candidate or null at the end.
     */
    struct addrinfo* ai_next;
};

MINIOS_POSIX_BEGIN
/**
 * @brief Rewinds the protocol enumeration.
 * @param stayopen Connection hint for a permanently resident database.
 */
void setprotoent(int stayopen) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the next protocol entry from the process cursor.
 * @return Borrowed record or null at end of enumeration.
 */
struct protoent* getprotoent(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Closes and resets the protocol enumeration.
 */
void endprotoent(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Rewinds the service enumeration.
 * @param stayopen Connection hint for a permanently resident database.
 */
void setservent(int stayopen) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the next service entry from the process cursor.
 * @return Borrowed record or null at end of enumeration.
 */
struct servent* getservent(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Closes and resets the service enumeration.
 */
void endservent(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Looks up a service by name.
 * @param name Canonical service name.
 * @param protocol Transport filter or null.
 * @return Borrowed record or null if absent.
 */
struct servent* getservbyname(const char* name, const char* protocol) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Looks up a service by port.
 * @param port Network-order port.
 * @param protocol Transport filter or null.
 * @return Borrowed record or null if absent.
 */
struct servent* getservbyport(int port, const char* protocol) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Looks up a protocol by name.
 * @param name Canonical name or alias.
 * @return Borrowed record or null if absent.
 */
struct protoent* getprotobyname(const char* name) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Looks up a protocol by number.
 * @param number Host-order protocol number.
 * @return Borrowed record or null if absent.
 */
struct protoent* getprotobynumber(int number) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Resolve either or both parts of an Internet socket address.
 */
int getnameinfo(
    const struct sockaddr* address,
    socklen_t              length,
    char*                  host,
    socklen_t              hostLength,
    char*                  service,
    socklen_t              serviceLength,
    int                    flags) MINIOS_POSIX_NOEXCEPT;
int getaddrinfo(
    const char*            node,
    const char*            service,
    const struct addrinfo* hints,
    struct addrinfo**      result) MINIOS_POSIX_NOEXCEPT;
void        freeaddrinfo(struct addrinfo* result) MINIOS_POSIX_NOEXCEPT;
const char* gai_strerror(int status) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
