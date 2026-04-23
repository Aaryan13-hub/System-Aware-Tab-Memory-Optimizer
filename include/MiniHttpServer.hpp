#ifndef MINI_HTTP_SERVER_HPP
#define MINI_HTTP_SERVER_HPP

// Minimal HTTP server using raw Winsock2, compatible with MinGW GCC 6.3.0.
// Supports POST routes only (no GET, no SSL). Single-threaded accept loop.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <string>
#include <functional>
#include <map>
#include <sstream>
#include <iostream>

class MiniHttpServer {
public:
    using Handler = std::function<std::string(const std::string& body)>;

    void Post(const std::string& path, Handler handler) {
        _routes[path] = handler;
    }

    // Blocks forever, accepting one connection at a time.
    bool listen(const char* host, int port) {
        WSADATA wsaData;
        if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) return false;

        SOCKET listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listenSock == INVALID_SOCKET) { WSACleanup(); return false; }

        // Allow port reuse
        int opt = 1;
        setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));

        struct sockaddr_in addr;
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = inet_addr(host);

        if (bind(listenSock, (struct sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
            closesocket(listenSock);
            WSACleanup();
            return false;
        }

        if (::listen(listenSock, SOMAXCONN) == SOCKET_ERROR) {
            closesocket(listenSock);
            WSACleanup();
            return false;
        }

        std::cout << "[MiniHttpServer] Listening on " << host << ":" << port << std::endl;

        while (true) {
            SOCKET clientSock = accept(listenSock, NULL, NULL);
            if (clientSock == INVALID_SOCKET) continue;

            _handleConnection(clientSock);
            closesocket(clientSock);
        }

        closesocket(listenSock);
        WSACleanup();
        return true;
    }

private:
    std::map<std::string, Handler> _routes;

    void _handleConnection(SOCKET sock) {
        // Read the entire HTTP request (up to 64KB)
        char buf[65536];
        int totalRead = 0;
        int bytesRead = 0;

        // Read in chunks until we have the full headers + body
        while (totalRead < (int)sizeof(buf) - 1) {
            bytesRead = recv(sock, buf + totalRead, sizeof(buf) - 1 - totalRead, 0);
            if (bytesRead <= 0) break;
            totalRead += bytesRead;
            buf[totalRead] = '\0';

            // Check if we have the full request (headers + body based on Content-Length)
            std::string partial(buf, totalRead);
            size_t headerEnd = partial.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                // Find Content-Length
                int contentLength = 0;
                size_t clPos = partial.find("Content-Length:");
                if (clPos == std::string::npos) clPos = partial.find("content-length:");
                if (clPos != std::string::npos) {
                    size_t valStart = clPos + 15; // len of "Content-Length:"
                    while (valStart < partial.size() && partial[valStart] == ' ') valStart++;
                    size_t valEnd = partial.find("\r\n", valStart);
                    if (valEnd != std::string::npos) {
                        contentLength = std::stoi(partial.substr(valStart, valEnd - valStart));
                    }
                }
                int bodyStart = (int)headerEnd + 4;
                int bodyReceived = totalRead - bodyStart;
                if (bodyReceived >= contentLength) break; // Got everything
            }
        }

        std::string request(buf, totalRead);

        // Parse method and path from first line: "POST /sync HTTP/1.1"
        size_t firstSpace = request.find(' ');
        size_t secondSpace = request.find(' ', firstSpace + 1);
        if (firstSpace == std::string::npos || secondSpace == std::string::npos) {
            _sendResponse(sock, 400, "{\"error\":\"bad request\"}");
            return;
        }

        std::string method = request.substr(0, firstSpace);
        std::string path = request.substr(firstSpace + 1, secondSpace - firstSpace - 1);

        // Extract body (everything after \r\n\r\n)
        std::string body;
        size_t headerEnd = request.find("\r\n\r\n");
        if (headerEnd != std::string::npos) {
            body = request.substr(headerEnd + 4);
        }

        // Handle CORS preflight (OPTIONS)
        if (method == "OPTIONS") {
            std::string resp = "HTTP/1.1 204 No Content\r\n"
                "Access-Control-Allow-Origin: *\r\n"
                "Access-Control-Allow-Methods: POST, OPTIONS\r\n"
                "Access-Control-Allow-Headers: Content-Type\r\n"
                "Content-Length: 0\r\n"
                "\r\n";
            send(sock, resp.c_str(), (int)resp.size(), 0);
            return;
        }

        // Route lookup
        auto it = _routes.find(path);
        if (it == _routes.end()) {
            _sendResponse(sock, 404, "{\"error\":\"not found\"}");
            return;
        }

        std::string responseBody = it->second(body);
        _sendResponse(sock, 200, responseBody);
    }

    void _sendResponse(SOCKET sock, int status, const std::string& body) {
        std::string statusText = (status == 200) ? "OK" : (status == 404 ? "Not Found" : "Bad Request");
        std::ostringstream oss;
        oss << "HTTP/1.1 " << status << " " << statusText << "\r\n"
            << "Content-Type: application/json\r\n"
            << "Access-Control-Allow-Origin: *\r\n"
            << "Access-Control-Allow-Methods: POST, OPTIONS\r\n"
            << "Access-Control-Allow-Headers: Content-Type\r\n"
            << "Content-Length: " << body.size() << "\r\n"
            << "\r\n"
            << body;
        std::string resp = oss.str();
        send(sock, resp.c_str(), (int)resp.size(), 0);
    }
};

#endif // MINI_HTTP_SERVER_HPP
