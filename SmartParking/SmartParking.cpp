// STAGE 5: Entry with shortest path (Graph + BFS) and Exit with verification. Active parking is saved in the database.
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
#include <vector>
#include <map>
#include <queue>
#include <ctime>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include "sqlite3.h"
using namespace std;

const int PORT = 8080;
const int NSLOTS = 20;
const string ADMIN_PIN = "1234";

// ---------- ARRAY: 20 parking slots ----------
string occ[NSLOTS];
bool blocked[NSLOTS];
string slotName(int i) { return string(1, 'A' + i / 5) + to_string(i % 5 + 1); }
bool isCarSlot(int i) { return (i / 5) % 2 == 0; }
bool slotFree(int i) { return occ[i].empty() && !blocked[i]; }
time_t occTime[NSLOTS];     // entry time of the parked vehicle
int occGate[NSLOTS];        // gate used for entry

// ---------- BST: vehicles organized by registration number ----------
struct Vehicle { string id, owner, no, type; };
struct BNode { Vehicle v; BNode* l, * r; BNode(Vehicle x) : v(x), l(0), r(0) {} };
class BST {
    BNode* root = 0;
    BNode* ins(BNode* n, Vehicle v) { if (!n) return new BNode(v); if (v.no < n->v.no) n->l = ins(n->l, v); else n->r = ins(n->r, v); return n; }
    BNode* del(BNode* n, const string& k) {
        if (!n) return 0;
        if (k < n->v.no) n->l = del(n->l, k);
        else if (k > n->v.no) n->r = del(n->r, k);
        else {
            if (!n->l) { BNode* t = n->r; delete n; return t; }
            if (!n->r) { BNode* t = n->l; delete n; return t; }
            BNode* m = n->r; while (m->l) m = m->l;
            n->v = m->v; n->r = del(n->r, m->v.no);
        }
        return n;
    }
    void in(BNode* n, vector<Vehicle>& o) { if (n) { in(n->l, o); o.push_back(n->v); in(n->r, o); } }
public:
    void insert(Vehicle v) { root = ins(root, v); }
    void remove(string k) { root = del(root, k); }
    Vehicle* find(const string& k) { BNode* n = root; while (n) { if (k == n->v.no) return &n->v; n = k < n->v.no ? n->l : n->r; } return 0; }
    vector<Vehicle> all() { vector<Vehicle> o; in(root, o); return o; }
} bst;
int seqNo = 1;

// ---------- small helper functions ----------
string norm(string s) { string o; for (char c : s) if (!isspace((unsigned char)c)) o += toupper((unsigned char)c); return o; }
string esc(const string& s) { string r; for (char c : s) { if (c == '<') r += "&lt;"; else if (c == '>') r += "&gt;"; else if (c == '&') r += "&amp;"; else if (c == '"') r += "&quot;"; else r += c; } return r; }
string urldec(const string& s) { string r; for (size_t i = 0; i < s.size(); i++) { if (s[i] == '+') r += ' '; else if (s[i] == '%' && i + 2 < s.size()) { r += (char)strtol(s.substr(i + 1, 2).c_str(), 0, 16); i += 2; } else r += s[i]; } return r; }
map<string, string> parseQuery(const string& q) { map<string, string> m; stringstream ss(q); string kv; while (getline(ss, kv, '&')) { size_t e = kv.find('='); if (e != string::npos) m[urldec(kv.substr(0, e))] = urldec(kv.substr(e + 1)); } return m; }

// ---------- GRAPH + BFS: shortest path from a gate to the nearest free slot ----------
// nodes: 0 = Gate 1, 1 = Gate 2, 2..5 = entrance of level A..D, 6..25 = slots A1..D5
vector<int> adj[26];
void addEdge(int a, int b) { adj[a].push_back(b); adj[b].push_back(a); }
void buildGraph() {
    addEdge(0, 2); addEdge(2, 3); addEdge(3, 4); addEdge(4, 5); addEdge(5, 1);          // gates and level entrances
    for (int L = 0; L < 4; L++) {
        addEdge(2 + L, 6 + L * 5);                                                       // level entrance -> first slot
        for (int k = 0; k < 4; k++) addEdge(6 + L * 5 + k, 6 + L * 5 + k + 1);           // slot -> next slot
    }
}
string nodeName(int n) {
    if (n == 0) return "Gate 1";
    if (n == 1) return "Gate 2";
    if (n < 6) return string("Level ") + char('A' + n - 2) + " entrance";
    return slotName(n - 6);
}
vector<int> bfs(int gate, bool car) {      // returns the path to the nearest free slot of the right type
    int par[26]; fill(par, par + 26, -2);
    queue<int> q; q.push(gate); par[gate] = -1;
    while (!q.empty()) {
        int n = q.front(); q.pop();
        if (n >= 6 && isCarSlot(n - 6) == car && slotFree(n - 6)) {
            vector<int> path; for (int c = n; c != -1; c = par[c]) path.insert(path.begin(), c);
            return path;
        }
        for (int m : adj[n]) if (par[m] == -2) { par[m] = n; q.push(m); }
    }
    return {};
}
int slotOf(const string& no) { for (int i = 0; i < NSLOTS; i++) if (occ[i] == no) return i; return -1; }   // linear search

// ---------- page design ----------
string makePage(const string& body) {
    string nav = "<div class=nav><a href='/'>Home</a><a href='/gate1'>Gate 1</a><a href='/gate2'>Gate 2</a><a href='/search'>Search</a><a href='/admin'>Admin</a></div>";
    return "<!DOCTYPE html><html><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<style>body{font-family:Arial;max-width:800px;margin:auto;padding:10px;background:#f4f6f8}"
        ".card{background:#fff;border:1px solid #ddd;border-radius:10px;padding:14px;margin:10px 0;overflow-x:auto}"
        ".nav a{display:inline-block;margin:2px;padding:7px 11px;background:#1d6fe8;color:#fff;border-radius:6px;text-decoration:none}"
        ".map{display:flex;gap:8px}.lv{flex:1;border:1px solid #ddd;border-radius:8px;padding:5px;text-align:center;font-size:13px}"
        ".s{border-radius:5px;padding:5px 0;margin:3px 0}.free{background:#d9f2e1}.occ{background:#f8d7d7}.blk{background:#ccc}"
        ".msg{padding:10px;border-radius:8px;background:#eef;border:1px solid #99c;margin:10px 0}"
        "table{border-collapse:collapse;width:100%;font-size:13px}td,th{border-bottom:1px solid #ddd;padding:5px;text-align:left}"
        "input,select,button{padding:8px;margin:3px 0;font-size:14px}input{width:95%}button{background:#1d6fe8;color:#fff;border:0;border-radius:6px}</style>"
        "</head><body><h1>Smart Parking System</h1>" + nav + body + "</body></html>";
}
string box(const string& m) { if (m.empty()) return ""; string h; for (char c : esc(m)) { if (c == '\n') h += "<br>"; else h += c; } return "<div class=msg>" + h + "</div>"; }

string mapHtml() {
    int fc = 0, fb = 0;
    string h = "<div class=card><h2>Parking map</h2><div class=map>";
    for (int L = 0; L < 4; L++) {
        h += string("<div class=lv><b>Level ") + char('A' + L) + "</b><br>" + (L % 2 == 0 ? "cars" : "bikes");
        for (int k = 0; k < 5; k++) {
            int i = L * 5 + k;
            string cls = blocked[i] ? "blk" : occ[i].empty() ? "free" : "occ";
            h += "<div class='s " + cls + "'>" + slotName(i) + (occ[i].empty() ? "" : "<br>" + esc(occ[i])) + "</div>";
            if (slotFree(i)) { if (isCarSlot(i)) fc++; else fb++; }
        }
        h += "</div>";
    }
    return h + "</div><p>Free cars: <b>" + to_string(fc) + "</b> | Free bikes: <b>" + to_string(fb) + "</b></p></div>";
}

// ---------- SQLite database (permanent storage) ----------
// Data lives in memory (in the BST) and is saved permanently in the database.
sqlite3* db = 0;
void sql(const string& q) { char* e = 0; if (sqlite3_exec(db, q.c_str(), 0, 0, &e) != SQLITE_OK) { cout << "DB error: " << (e ? e : "") << "\n"; sqlite3_free(e); } }
void runSql(const char* q, const vector<string>& args) {          // INSERT (? = safe parameter)
    sqlite3_stmt* st;
    if (sqlite3_prepare_v2(db, q, -1, &st, 0) != SQLITE_OK) { cout << "DB error (prepare)\n"; return; }
    for (size_t i = 0; i < args.size(); i++) sqlite3_bind_text(st, (int)i + 1, args[i].c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_step(st); sqlite3_finalize(st);
}
vector<vector<string>> querySql(const char* q) {                   // SELECT -> rows of text
    vector<vector<string>> rows; sqlite3_stmt* st;
    if (sqlite3_prepare_v2(db, q, -1, &st, 0) != SQLITE_OK) return rows;
    int n = sqlite3_column_count(st);
    while (sqlite3_step(st) == SQLITE_ROW) {
        vector<string> r;
        for (int i = 0; i < n; i++) { const unsigned char* t = sqlite3_column_text(st, i); r.push_back(t ? (const char*)t : ""); }
        rows.push_back(r);
    }
    sqlite3_finalize(st); return rows;
}
void openDb() {
    if (sqlite3_open("parking.db", &db) != SQLITE_OK) { cout << "Could not open the database.\n"; exit(1); }
    sql("CREATE TABLE IF NOT EXISTS Vehicles(Vehicle_ID TEXT PRIMARY KEY, Owner_Name TEXT, Registration_Number TEXT UNIQUE, Vehicle_Type TEXT);"
        "CREATE TABLE IF NOT EXISTS ActiveParking(Slot_Index INTEGER PRIMARY KEY, Registration_Number TEXT, Entry_Time INTEGER, Gate_Used INTEGER);");
}
void saveAll() {                       // after every change: memory -> database
    sql("BEGIN;DELETE FROM Vehicles;DELETE FROM ActiveParking;");
    for (auto& v : bst.all()) runSql("INSERT INTO Vehicles VALUES(?,?,?,?)", { v.id, v.owner, v.no, v.type });
    for (int i = 0; i < NSLOTS; i++)
        if (!occ[i].empty()) runSql("INSERT INTO ActiveParking VALUES(?,?,?,?)", { to_string(i), occ[i], to_string((long long)occTime[i]), to_string(occGate[i]) });
    sql("COMMIT;");
}
void loadAll() {                       // at program start: database -> memory (BST)
    for (auto& r : querySql("SELECT Vehicle_ID,Owner_Name,Registration_Number,Vehicle_Type FROM Vehicles")) {
        bst.insert({ r[0], r[1], r[2], r[3] });
        seqNo = max(seqNo, atoi(r[0].c_str() + 1) + 1);       // next ID: V001, V002 ...
    }
    for (auto& r : querySql("SELECT Slot_Index,Registration_Number,Entry_Time,Gate_Used FROM ActiveParking")) {
        int i = atoi(r[0].c_str());
        if (i >= 0 && i < NSLOTS) { occ[i] = r[1]; occTime[i] = atoll(r[2].c_str()); occGate[i] = atoi(r[3].c_str()); }
    }
}

// ---------- operations ----------
string registerVehicle(string owner, string no, string type) {
    no = norm(no);
    if (owner.empty() || no.empty() || (type != "car" && type != "bike")) return "Invalid input.";
    if (bst.find(no)) return "This vehicle number is already registered.";
    char b[10]; snprintf(b, 10, "V%03d", seqNo++);
    bst.insert({ b, owner, no, type });
    saveAll();
    return string("Registered. Unique ID: ") + b;
}
string deleteVehicle(string id) {
    for (auto& v : bst.all()) if (v.id == id) {
        if (slotOf(v.no) >= 0) return "Vehicle is currently parked. Please exit it first.";
        bst.remove(v.no); saveAll(); return "Vehicle deleted.";
    }
    return "Vehicle ID not found.";
}
string searchVehicle(string no) {
    no = norm(no); Vehicle* v = bst.find(no);          // BST search
    if (!v) return "Not found.";
    return "ID: " + v->id + "\nOwner: " + v->owner + "\nType: " + v->type;
}

string doEntry(int gate, string no) {
    no = norm(no); Vehicle* v = bst.find(no);
    if (!v) return "Vehicle is not registered. Please register it through the admin.";
    if (slotOf(no) >= 0) return "This vehicle is already in slot " + slotName(slotOf(no)) + ".";
    vector<int> p = bfs(gate - 1, v->type == "car");              // Graph + BFS
    if (p.empty()) return "All slots of this type are full. (The waiting queue will be added in Stage 6.)";
    int s = p.back() - 6;
    occ[s] = no; occTime[s] = time(0); occGate[s] = gate; saveAll();
    string r = "Slot assigned: " + slotName(s) + " (" + to_string(p.size() - 1) + " steps)\nShortest path: ";
    for (size_t i = 0; i < p.size(); i++) r += nodeName(p[i]) + (i + 1 < p.size() ? " -> " : "");
    return r;
}
string doExit(string no) {
    no = norm(no); int s = slotOf(no);
    if (s < 0) return "Verification failed: this vehicle is not in any active slot.";
    occ[s] = ""; saveAll();
    return "Verified. Slot " + slotName(s) + " is now free. Thank you!";
}

string gatePage(int g, const string& msg) {
    string n = to_string(g);
    return makePage("<div class=card><h2>Gate " + n + "</h2>" + box(msg) +
        "<form action='/act'><input type=hidden name=g value=" + n + "><input name=no placeholder='Vehicle number' required><br>"
        "<button name=a value=entry>Entry</button> <button name=a value=exit>Exit</button></form></div>" + mapHtml());
}

string adminPage(const string& msg) {
    string h = "<div class=card><h2>Admin</h2><a href='/a/logout'>[logout]</a>" + box(msg) +
        "<h3>Register vehicle</h3><form action='/a/register'><input name=owner placeholder='Owner name' required>"
        "<input name=no placeholder='Vehicle number' required><select name=type><option>car</option><option>bike</option></select>"
        "<button>Register</button></form>"
        "<h3>Registered vehicles (BST in-order)</h3><table><tr><th>ID</th><th>Owner</th><th>Number</th><th>Type</th><th></th></tr>";
    for (auto& v : bst.all()) h += "<tr><td>" + v.id + "</td><td>" + esc(v.owner) + "</td><td>" + esc(v.no) + "</td><td>" + v.type + "</td><td><a href='/a/delete?id=" + v.id + "'>[delete]</a></td></tr>";
    return makePage(h + "</table></div>");
}

// ---------- routing ----------
string route(const string& path, map<string, string>& q, bool& admin, bool& setCookie, bool& clearCookie) {
    if (path == "/") return makePage(mapHtml());
    if (path == "/gate1" || path == "/gate2") return gatePage(path[5] - '0', "");
    if (path == "/act") {
        int g = atoi(q["g"].c_str()) == 2 ? 2 : 1;
        return gatePage(g, q["a"] == "entry" ? doEntry(g, q["no"]) : doExit(q["no"]));
    }
    if (path == "/search") {
        string r = q.count("no") ? searchVehicle(q["no"]) : "";
        return makePage("<div class=card><h2>Search vehicle (BST)</h2><form action='/search'><input name=no placeholder='Vehicle number' required><button>Search</button></form>" + box(r) + "</div>");
    }
    if (path == "/admin" || path == "/admin/login") {
        if (path == "/admin/login" && q["pin"] == ADMIN_PIN) { admin = true; setCookie = true; return adminPage(""); }
        if (admin) return adminPage("");
        return makePage("<div class=card><h2>Admin login</h2>" + string(path == "/admin/login" ? box("Incorrect PIN.") : "") +
            "<form action='/admin/login'><input type=password name=pin placeholder='PIN' required><button>Login</button></form></div>");
    }
    if (path.rfind("/a/", 0) == 0) {
        if (!admin) return makePage("<div class=card>Please <a href='/admin'>log in as admin</a> first.</div>");
        string a = path.substr(3);
        if (a == "logout") { clearCookie = true; admin = false; return makePage("<div class=card>Logged out.</div>"); }
        if (a == "register") return adminPage(registerVehicle(q["owner"], q["no"], q["type"]));
        if (a == "delete") return adminPage(deleteVehicle(q["id"]));
    }
    return makePage("<div class=card>Page not found.</div>");
}

int main() {
    buildGraph(); openDb(); loadAll();
#ifdef _WIN32
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
#endif
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
    sockaddr_in a; memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY); a.sin_port = htons(PORT);
    if (bind(s, (sockaddr*)&a, sizeof(a)) != 0 || listen(s, 10) != 0) { cout << "Port is already in use.\n"; return 1; }
    cout << "Server running at: http://localhost:" << PORT << "\n";
#ifdef _WIN32
    ShellExecuteA(0, "open", ("http://localhost:" + to_string(PORT)).c_str(), 0, 0, SW_SHOWNORMAL);
#endif
    while (true) {
        SOCKET c = accept(s, 0, 0); if (c == INVALID_SOCKET) continue;
        char buf[8192]; int n = recv(c, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            buf[n] = 0; string req(buf);
            stringstream ls(req.substr(0, req.find("\r\n"))); string method, target; ls >> method >> target;   // "GET /search?no=ABC HTTP/1.1"
            string path = target, query; size_t qm = target.find('?');
            if (qm != string::npos) { path = target.substr(0, qm); query = target.substr(qm + 1); }
            map<string, string> q = parseQuery(query);
            bool admin = req.find("adm=ok") != string::npos, setC = false, clrC = false;     // login cookie
            string body = path == "/favicon.ico" ? "" : route(path, q, admin, setC, clrC);
            string res = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + to_string(body.size()) + "\r\nConnection: close\r\n";
            if (setC) res += "Set-Cookie: adm=ok; Path=/\r\n";
            if (clrC) res += "Set-Cookie: adm=; Path=/; Max-Age=0\r\n";
            res += "\r\n" + body;
            send(c, res.c_str(), (int)res.size(), 0);
        }
        closesocket(c);
    }
}