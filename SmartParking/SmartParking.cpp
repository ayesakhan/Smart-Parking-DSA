// STAGE 1: chhota web server. Program chalane par browser khud khulta hai.
#ifdef _WIN32
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <winsock2.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define closesocket close
#endif
#include <iostream>
#include <string>
#include <sstream>
#include <cstring>
using namespace std;

const int PORT = 8080;

// Page ka design (browser ko bheja jata hai)
string makePage(const string& body) {
    return "<!DOCTYPE html><html><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<style>body{font-family:Arial;max-width:800px;margin:auto;padding:10px;background:#f4f6f8}"
        ".card{background:#fff;border:1px solid #ddd;border-radius:10px;padding:14px;margin:10px 0}</style>"
        "</head><body><h1>Smart Parking System</h1>" + body + "</body></html>";
}

// Kaun sa link khule to kya dikhana hai
string route(const string& path) {
    if (path == "/") return makePage("<div class=card><h2>Welcome</h2>Server chal raha hai. Stage 1 complete!</div>");
    return makePage("<div class=card>Page nahi mila.</div>");
}

int main() {
#ifdef _WIN32
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
#endif
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
    sockaddr_in a; memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY); a.sin_port = htons(PORT);
    if (bind(s, (sockaddr*)&a, sizeof(a)) != 0 || listen(s, 10) != 0) { cout << "Port use mein hai.\n"; return 1; }
    cout << "Server chal raha hai: http://localhost:" << PORT << "\n";
#ifdef _WIN32
    ShellExecuteA(0, "open", ("http://localhost:" + to_string(PORT)).c_str(), 0, 0, SW_SHOWNORMAL);
#endif
    while (true) {
        SOCKET c = accept(s, 0, 0); if (c == INVALID_SOCKET) continue;
        char buf[4096]; int n = recv(c, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            buf[n] = 0;
            stringstream ls{ string(buf) }; string method, target; ls >> method >> target;
            string body = target == "/favicon.ico" ? "" : route(target);
            string res = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            send(c, res.c_str(), (int)res.size(), 0);
        }
        closesocket(c);
    }
}