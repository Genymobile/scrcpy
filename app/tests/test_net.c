#include "common.h"

#include <assert.h>

#include "util/net.h"

static sc_socket listen_on_available_port(uint16_t *port) {
    for (uint16_t p = 27183; p < 27283; ++p) {
        sc_socket socket = net_socket();
        assert(socket != SC_SOCKET_NONE);

        if (net_listen(socket, IPV4_LOCALHOST, p, 1)) {
            *port = p;
            return socket;
        }

        net_close(socket);
    }

    assert(!"No available port");
    return SC_SOCKET_NONE;
}

static void test_listen_port_in_use(void) {
    uint16_t port;
    sc_socket server_socket = listen_on_available_port(&port);

    // Another socket must not listen on the same port at the same time
    sc_socket socket = net_socket();
    assert(socket != SC_SOCKET_NONE);
    bool ok = net_listen(socket, IPV4_LOCALHOST, port, 1);
    assert(!ok);

    net_close(socket);
    net_close(server_socket);
}

static void test_listen_port_in_time_wait(void) {
    uint16_t port;
    sc_socket server_socket = listen_on_available_port(&port);

    sc_socket client = net_socket();
    assert(client != SC_SOCKET_NONE);
    bool ok = net_connect(client, IPV4_LOCALHOST, port);
    assert(ok);

    sc_socket accepted = net_accept(server_socket);
    assert(accepted != SC_SOCKET_NONE);

    net_close(server_socket);
    // Close this side first so that the port is in TIME_WAIT state
    net_close(accepted);
    net_close(client);

    // It must be possible to listen on this port again immediately
    server_socket = net_socket();
    assert(server_socket != SC_SOCKET_NONE);
    ok = net_listen(server_socket, IPV4_LOCALHOST, port, 1);
    assert(ok);

    net_close(server_socket);
}

int main(int argc, char *argv[]) {
    (void) argc;
    (void) argv;

    bool ok = net_init();
    assert(ok);

    test_listen_port_in_use();
    test_listen_port_in_time_wait();

    net_cleanup();

    return 0;
}
