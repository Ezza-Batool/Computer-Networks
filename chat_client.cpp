
#include <iostream>
#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include "net.hpp"

int main(int argc, char* argv[]) {
    try {
        net::Runtime runtime;

        std::string host = "127.0.0.1";
        std::string port = "6000";

        if (argc >= 2) host = argv[1];
        if (argc >= 3) port = argv[2];

        net::Socket server = net::tcp_connect(
            host.c_str(), port.c_str()
        );

        socket_t sock = server.get();

        std::cout << "Connected to chat server!\n";
        std::cout << "Commands: /nick NAME, /who, /quit\n";

        std::atomic<bool> connected{true};
        std::mutex output_mutex;

        // Receiver thread: receives messages from server.
        std::thread receiver([&]() {
            char buffer[1024];

            while (true) {
                long long received = net::recv_some(
                    sock, buffer, sizeof(buffer)
                );

                if (received <= 0) {
                    break;
                }

                std::lock_guard<std::mutex> lock(output_mutex);

                std::cout.write(buffer, received);
                std::cout.flush();
            }

            connected = false;

            std::lock_guard<std::mutex> lock(output_mutex);
            std::cout << "\nDisconnected from server.\n";
        });

        // Main thread: reads and sends keyboard messages.
        std::string line;
        bool quit_sent = false;

        while (connected && std::getline(std::cin, line)) {
            std::string message = line + "\n";

            if (!net::send_all(
                    sock, message.c_str(), message.size())) {
                std::cout << "Message could not be sent.\n";
                break;
            }

            if (line == "/quit") {
                quit_sent = true;
                break;
            }
        }

        // Send quit command if input ends unexpectedly.
        if (!quit_sent && connected) {
            const std::string quit_message = "/quit\n";
            net::send_all(
                sock, quit_message.c_str(), quit_message.size()
            );
        }

        net::shutdown_send(sock);

        if (receiver.joinable()) {
            receiver.join();
        }
    }
    catch (const std::exception& e) {
        std::cerr << "Client error: " << e.what() << '\n';
        return 1;
    }

    return 0;
}
