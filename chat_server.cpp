
// chat_server.cpp
// Multi-user chat server (Windows and Linux)

#include <iostream>
#include <string>
#include <array>
#include <cctype>
#include "net.hpp"

constexpr int MAX_CLIENTS = 60;
constexpr int PORT = 6000;
constexpr size_t MAX_LINE = 1024;

struct Client {
    socket_t socket = INVALID_SOCK;
    std::string name;
    std::string inbuf;
};

std::array<Client, MAX_CLIENTS> clients;
int next_user_number = 1;

bool send_line(socket_t s, const std::string& message) {
    std::string data = message + "\n";
    return net::send_all(s, data.c_str(), data.size());
}

void broadcast(const std::string& message, int except = -1) {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (i != except && clients[i].socket != INVALID_SOCK) {
            if (!send_line(clients[i].socket, message)) {
                std::cerr << "Could not send to " << clients[i].name << '\n';
            }
        }
    }
}

void disconnect_client(int index) {
    if (clients[index].socket == INVALID_SOCK) return;

    std::string old_name = clients[index].name;

    net::close_socket(clients[index].socket);
    clients[index].socket = INVALID_SOCK;
    clients[index].name.clear();
    clients[index].inbuf.clear();

    std::cout << old_name << " left\n";
    broadcast(old_name + " left");
}

bool valid_name(const std::string& name) {
    if (name.empty() || name.size() > 16) return false;

    for (unsigned char ch : name) {
        if (!std::isalnum(ch) && ch != '_') return false;
    }
    return true;
}

bool name_in_use(const std::string& name, int current) {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (i != current &&
            clients[i].socket != INVALID_SOCK &&
            clients[i].name == name) {
            return true;
        }
    }
    return false;
}

bool handle_line(int index, std::string line) {
    Client& client = clients[index];

    // Remove carriage return from CRLF lines.
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }

    if (line == "/quit") {
        disconnect_client(index);
        return false;
    }

    if (line == "/who") {
        std::string users = "Users:";
        for (const auto& c : clients) {
            if (c.socket != INVALID_SOCK) {
                users += " " + c.name;
            }
        }

        if (!send_line(client.socket, users)) {
            disconnect_client(index);
            return false;
        }
        return true;
    }

    if (line.rfind("/nick ", 0) == 0) {
        std::string new_name = line.substr(6);

        if (!valid_name(new_name)) {
            send_line(client.socket,
                      "Error: name must contain 1-16 letters, digits, or _");
            return true;
        }

        if (name_in_use(new_name, index)) {
            send_line(client.socket, "Error: that name is in use");
            return true;
        }

        std::string old_name = client.name;
        client.name = new_name;

        broadcast(old_name + " is now " + new_name);
        std::cout << old_name << " is now " << new_name << '\n';
        return true;
    }

    if (!line.empty() && line[0] == '/') {
        send_line(client.socket, "Error: unknown command");
        return true;
    }

    if (!line.empty()) {
        std::string message = client.name + ": " + line;
        broadcast(message, index);
        std::cout << message << '\n';
    }

    return true;
}

int main() {
    try {
        net::Runtime runtime;

        net::Socket listener = net::tcp_listen("6000", MAX_CLIENTS);

        std::cout << "Chat server is running on port "
                  << PORT << '\n';
        std::cout << "Waiting for clients...\n";

        while (true) {
            fd_set read_set;
            FD_ZERO(&read_set);
            FD_SET(listener.get(), &read_set);

            socket_t max_socket = listener.get();

            for (const auto& client : clients) {
                if (client.socket != INVALID_SOCK) {
                    FD_SET(client.socket, &read_set);
                    if (client.socket > max_socket) {
                        max_socket = client.socket;
                    }
                }
            }

            int ready = select(
                static_cast<int>(max_socket) + 1,
                &read_set,
                nullptr,
                nullptr,
                nullptr
            );

            if (ready < 0) {
                std::cerr << "select() failed: "
                          << net::error_text(net::last_error()) << '\n';
                continue;
            }

            // Check for a new connection.
            if (FD_ISSET(listener.get(), &read_set)) {
                sockaddr_in address{};
                sock_len address_length = sizeof(address);

                socket_t new_socket = accept(
                    listener.get(),
                    reinterpret_cast<sockaddr*>(&address),
                    &address_length
                );

                if (new_socket != INVALID_SOCK) {
                    int free_slot = -1;

                    for (int i = 0; i < MAX_CLIENTS; ++i) {
                        if (clients[i].socket == INVALID_SOCK) {
                            free_slot = i;
                            break;
                        }
                    }

                    if (free_slot == -1) {
                        send_line(new_socket, "Error: server is full");
                        net::close_socket(new_socket);
                    } else {
                        Client& c = clients[free_slot];
                        c.socket = new_socket;
                        c.name = "user" + std::to_string(next_user_number++);
                        c.inbuf.clear();

                        send_line(c.socket, "Welcome " + c.name);
                        std::cout << c.name << " joined\n";

                        broadcast(c.name + " joined", free_slot);
                    }
                }
            }

            // Check existing clients for incoming data.
            for (int i = 0; i < MAX_CLIENTS; ++i) {
                if (clients[i].socket == INVALID_SOCK) continue;

                socket_t s = clients[i].socket;

                if (!FD_ISSET(s, &read_set)) continue;

                char buffer[1024];
                long long received = net::recv_some(
                    s, buffer, sizeof(buffer)
                );

                if (received <= 0) {
                    disconnect_client(i);
                    continue;
                }

                clients[i].inbuf.append(
                    buffer, static_cast<size_t>(received)
                );

                bool disconnected = false;

                // Process every complete line in the input buffer.
                size_t newline_position;

                while ((newline_position =
                        clients[i].inbuf.find('\n')) != std::string::npos) {

                    std::string line =
                        clients[i].inbuf.substr(0, newline_position);

                    clients[i].inbuf.erase(0, newline_position + 1);

                    if (line.size() > MAX_LINE) {
                        send_line(clients[i].socket,
                                  "Error: line is too long");
                        disconnect_client(i);
                        disconnected = true;
                        break;
                    }

                    if (!handle_line(i, line)) {
                        disconnected = true;
                        break;
                    }
                }

                if (disconnected) continue;

                // Reject a line that exceeds the limit before newline.
                if (clients[i].inbuf.size() > MAX_LINE) {
                    send_line(clients[i].socket,
                              "Error: line is too long");
                    disconnect_client(i);
                }
            }
        }
    }
    catch (const std::exception& e) {
        std::cerr << "Server error: " << e.what() << '\n';
        return 1;
    }

    return 0;
}
