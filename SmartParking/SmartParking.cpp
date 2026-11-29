// STAGE 2: Parking map (ARRAY). 20 slots: A, C = cars, B, D = bikes.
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
const int NSLOTS = 20;

// ---------- ARRAY: 20 parking slots ----------
string occ[NSLOTS];        // slot mein kaun si gaari hai (khali = "")
bool blocked[NSLOTS];      // maintenance ke liye band slot

string slotName(int i) { return string(1, 'A' + i / 5) + to_string(i % 5 + 1); }
bool isCarSlot(int i) { return (i / 5) % 2 == 0; }
bool slotFree(int i) { return occ[i].empty() && !blocked[i]; }

// Page ka design (browser ko bheja jata hai)
string makePage(const string& body) {
    string nav = "<div class=nav><a href='/'>Home</a><a href='/gate1'>Gate 1</a><a href='/gate2'>Gate 2</a></div>";
    return "<!DOCTYPE html><html><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<style>body{font-family:Arial;max-width:800px;margin:auto;padding:10px;background:#f4f6f8}"
        ".card{background:#fff;border:1px solid #ddd;border-radius:10px;padding:14px;margin:10px 0}"
        ".nav a{display:inline-block;margin:2px;padding:7px 11px;background:#1d6fe8;color:#fff;border-radius:6px;text-decoration:none}"
        ".map{display:flex;gap:8px}.lv{flex:1;border:1px solid #ddd;border-radius:8px;padding:5px;text-align:center;font-size:13px}"
        ".s{border-radius:5px;padding:5px 0;margin:3px 0}.free{background:#d9f2e1}.occ{background:#f8d7d7}.blk{background:#ccc}</style>"
        "</head><body><h1>Smart Parking System</h1>" + nav + body + "</body></html>";
}

// Parking map: array par loop chala kar har slot ka rang banta hai
string mapHtml() {
    int fc = 0, fb = 0;
    string h = "<div class=card><h2>Parking map</h2><div class=map>";
    for (int L = 0; L < 4; L++) {
        h += string("<div class=lv><b>Level ") + char('A' + L) + "</b><br>" + (L % 2 == 0 ? "cars" : "bikes");
        for (int k = 0; k < 5; k++) {
            int i = L * 5 + k;
            string cls = blocked[i] ? "blk" : occ[i].empty() ? "free" : "occ";
            h += "<div class='s " + cls + "'>" + slotName(i) + (occ[i].empty() ? "" : "<br>" + occ[i]) + "</div>";
            if (slotFree(i)) { if (isCarSlot(i)) fc++; else fb++; }
        }
        h += "</div>";
    }
    return h + "</div><p>Free cars: <b>" + to_string(fc) + "</b> | Free bikes: <b>" + to_string(fb) + "</b></p></div>";
}

// Route: kaun sa link khule to kya dikhana hai
string route(const string& path) {
    if (path == "/") return makePage(mapHtml());
    if (path == "/gate1" || path == "/gate2") return makePage("<div class=card><h2>Gate page</h2>Entry/Exit Stage 4 mein banega.</div>" + mapHtml());
    return makePage("<div class=card>Page nahi mila.</div>");
}

int main() {
    occ[0] = "DEMO-1"; occ[7] = "DEMO-2"; blocked[12] = true;   // sirf dekhne ke liye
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