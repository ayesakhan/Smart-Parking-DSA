// STAGE 7: Wanted vehicles, slot blocking, Undo (Stack) and reports.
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
const int UNIT = 60;          // DEMO: 60 seconds = 1 "hour". Use 3600 for real hours.
int rateOf(const string& type) { return type == "car" ? 50 : 20; }   // Rs per hour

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
vector<pair<string, string>> wanted;     // wanted vehicles: number, note

// ---------- QUEUE (linked): waiting vehicles, first in first out ----------
struct QNode { string no; int gate; QNode* next; };
class WaitQueue {
    QNode* f = 0, * r = 0;
public:
    void enqueueFront(const string& no, int g) { QNode* n = new QNode{ no, g, f }; f = n; if (!r) r = n; }
    void enqueue(const string& no, int g) { QNode* n = new QNode{ no, g, 0 }; if (!r) f = r = n; else { r->next = n; r = n; } }
    bool contains(const string& no) { for (QNode* p = f; p; p = p->next) if (p->no == no) return true; return false; }
    bool remove(const string& no) {
        QNode* prev = 0, * p = f;
        while (p && p->no != no) { prev = p; p = p->next; }
        if (!p) return false;
        if (prev) prev->next = p->next; else f = p->next;
        if (p == r) r = prev;
        delete p; return true;
    }
    // dequeue: the first waiting vehicle of this type (car or bike)
    bool dequeueType(bool car, string& no, int& g) {
        for (QNode* p = f; p; p = p->next) {
            Vehicle* v = bst.find(p->no);
            if (v && ((v->type == "car") == car)) { no = p->no; g = p->gate; remove(no); return true; }
        }
        return false;
    }
    vector<pair<string, int>> items() { vector<pair<string, int>> o; for (QNode* p = f; p; p = p->next) o.push_back({ p->no, p->gate }); return o; }
} waitQ;

// ---------- LINKED LIST: parking history ----------
struct Rec { string no; int slot; time_t in, out; int fee; bool paid; Rec* next; };
Rec* head = 0, * tail = 0;
void addRec(const Rec& x) { Rec* n = new Rec(x); n->next = 0; if (!head) head = tail = n; else { tail->next = n; tail = n; } }
bool removeRecAt(int idx) {                      // idx starts from 1
    Rec* prev = 0, * p = head; int i = 1;
    while (p && i < idx) { prev = p; p = p->next; i++; }
    if (!p) return false;
    if (prev) prev->next = p->next; else head = p->next;
    if (p == tail) tail = prev;
    delete p; return true;
}
void removeLastRec() {
    if (!head) return;
    if (head == tail) { delete head; head = tail = 0; return; }
    Rec* p = head; while (p->next != tail) p = p->next;
    delete tail; tail = p; p->next = 0;
}
bool markPaid(int idx) { Rec* p = head; for (int i = 1; p && i < idx; i++) p = p->next; if (!p) return false; p->paid = true; return true; }
vector<Rec> recsCopy() { vector<Rec> v; for (Rec* p = head; p; p = p->next) v.push_back(*p); return v; }

// ---------- STACK: undo of recent operations (last in first out) ----------
struct Op { char kind; string no; int slot; int gate; time_t t; };   // R = register, E = entry, Q = entry from queue, X = exit
class UndoStack {
    vector<Op> a;
public:
    void push(Op o) { if (a.size() >= 100) a.erase(a.begin()); a.push_back(o); }
    bool pop(Op& o) { if (a.empty()) return false; o = a.back(); a.pop_back(); return true; }
    bool peek(Op& o) { if (a.empty()) return false; o = a.back(); return true; }
} undoSt;

// ---------- SORTING: Bubble Sort and Insertion Sort ----------
typedef bool (*Cmp)(const Rec&, const Rec&);
void bubbleSort(vector<Rec>& a, Cmp gt) { for (size_t i = 0; i < a.size(); i++) for (size_t j = 0; j + 1 < a.size() - i; j++) if (gt(a[j], a[j + 1])) swap(a[j], a[j + 1]); }
void insertionSort(vector<Rec>& a, Cmp gt) { for (size_t i = 1; i < a.size(); i++) { Rec x = a[i]; int j = (int)i - 1; while (j >= 0 && gt(a[j], x)) { a[j + 1] = a[j]; j--; } a[j + 1] = x; } }
bool gtNo(const Rec& a, const Rec& b) { return a.no > b.no; }
bool gtFee(const Rec& a, const Rec& b) { return a.fee > b.fee; }
bool gtDur(const Rec& a, const Rec& b) { return (a.out - a.in) > (b.out - b.in); }
bool gtIn(const Rec& a, const Rec& b) { return a.in > b.in; }
string tstr(time_t t) { char b[20]; strftime(b, 20, "%d-%m %H:%M:%S", localtime(&t)); return b; }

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
    string nav = "<div class=nav><a href='/'>Home</a><a href='/gate1'>Gate 1</a><a href='/gate2'>Gate 2</a><a href='/history'>History</a><a href='/search'>Search</a><a href='/admin'>Admin</a></div>";
    return "<!DOCTYPE html><html><head><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<style>"
        ":root{--main:#0f766e;--dark:#115e59;--light:#ccfbf1;--bg:#f0f5f4;--text:#1f2937}"            // change these 5 colors to re-theme the site
        "body{font-family:'Segoe UI',Arial,sans-serif;max-width:860px;margin:auto;padding:14px;background:var(--bg);color:var(--text)}"
        "h1{background:linear-gradient(135deg,var(--main),var(--dark));color:#fff;padding:18px;border-radius:14px;font-size:24px;margin:0 0 12px}"
        "h2{color:var(--dark);margin-top:0}"
        ".card{background:#fff;border-radius:14px;padding:16px;margin:12px 0;overflow-x:auto;box-shadow:0 2px 8px rgba(0,0,0,.08);animation:fadeUp .6s ease both}"
        ".nav a{display:inline-block;margin:3px;padding:9px 14px;background:var(--main);color:#fff;border-radius:20px;text-decoration:none;font-weight:600;transition:transform .15s,background .15s}"
        ".nav a:hover{background:var(--dark);transform:translateY(-2px)}"
        ".map{display:flex;gap:10px}.lv{flex:1;border-radius:12px;padding:8px;text-align:center;font-size:13px;background:#f8fafc;border:1px solid #e5e7eb}"
        ".s{border-radius:8px;padding:7px 0;margin:4px 0;font-weight:600;transition:transform .15s}.s:hover{transform:scale(1.06)}"
        ".free{background:#bbf7d0;color:#166534}.occ{background:#fecaca;color:#991b1b}.blk{background:#d1d5db;color:#6b7280}"
        ".car{display:inline-block;font-size:22px;animation:drive .9s ease both}"
        ".msg{padding:12px;border-radius:10px;background:var(--light);border-left:5px solid var(--main);margin:10px 0;animation:fadeUp .4s ease both}"
        ".msg.bad{background:#b42318;color:#fff;font-weight:bold;border-left-color:#7f1d1d;animation:shake .5s ease}"
        "table{border-collapse:collapse;width:100%;font-size:14px}th{background:var(--light);color:var(--dark)}"
        "td,th{border-bottom:1px solid #e5e7eb;padding:8px;text-align:left}"
        "input,select,button{padding:10px;margin:4px 0;font-size:15px;border-radius:8px}"
        "input,select{width:95%;border:1px solid #cbd5e1}"
        "button{background:var(--main);color:#fff;border:0;cursor:pointer;font-weight:600;transition:transform .1s,background .15s}"
        "button:hover{background:var(--dark)}button:active{transform:scale(.95)}"
        "a{color:var(--main)}"
        // welcome screen (opens when a QR code is scanned): shows for 2.4 seconds, then fades out
        ".splash{position:fixed;inset:0;z-index:99;background:linear-gradient(135deg,var(--main),var(--dark));color:#fff;display:flex;flex-direction:column;align-items:center;justify-content:center;text-align:center;animation:splashOut .6s ease 2.4s forwards}"
        ".splash .logo{font-size:90px;animation:pop .9s ease both}"
        ".splash h2{color:#fff;font-size:30px;margin:10px;animation:fadeUp 1s ease .3s both}"
        ".splash p{animation:fadeUp 1s ease .6s both}"
        ".dots span{display:inline-block;width:11px;height:11px;margin:4px;background:#fff;border-radius:50%;animation:bounce 1s infinite}"
        ".dots span:nth-child(2){animation-delay:.2s}.dots span:nth-child(3){animation-delay:.4s}"
        "@keyframes splashOut{to{opacity:0;visibility:hidden}}"
        "@keyframes pop{0%{transform:scale(0) rotate(-90deg);opacity:0}70%{transform:scale(1.2)}100%{transform:scale(1);opacity:1}}"
        "@keyframes fadeUp{from{opacity:0;transform:translateY(18px)}to{opacity:1;transform:none}}"
        "@keyframes drive{from{opacity:0;transform:translateX(-40px)}to{opacity:1;transform:none}}"
        "@keyframes bounce{0%,100%{transform:translateY(0)}50%{transform:translateY(-10px)}}"
        "@keyframes shake{0%,100%{transform:translateX(0)}25%{transform:translateX(-8px)}75%{transform:translateX(8px)}}"
        "</style>"
        "</head><body><h1>&#127359; Smart Parking System</h1>" + nav + body + "</body></html>";
}
string box(const string& m) { if (m.empty()) return ""; string h; for (char c : esc(m)) { if (c == '\n') h += "<br>"; else h += c; } return string("<div class='msg") + (m.find("WANTED") != string::npos ? " bad" : "") + "'>" + h + "</div>"; }

string mapHtml() {
    int fc = 0, fb = 0;
    string h = "<div class=card><h2>Parking map</h2><div class=map>";
    for (int L = 0; L < 4; L++) {
        h += string("<div class=lv><b>Level ") + char('A' + L) + "</b><br>" + (L % 2 == 0 ? "cars" : "bikes");
        for (int k = 0; k < 5; k++) {
            int i = L * 5 + k;
            string cls = blocked[i] ? "blk" : occ[i].empty() ? "free" : "occ";
            string icon = blocked[i] ? "&#128679; " : "";                                        // roadwork sign on blocked slots
            if (!occ[i].empty()) icon = string("<span class=car>") + (isCarSlot(i) ? "&#128663;" : "&#127949;") + "</span><br>";   // car or motorcycle on occupied slots
            h += "<div class='s " + cls + "'>" + icon + slotName(i) + (occ[i].empty() ? "" : "<br>" + esc(occ[i])) + "</div>";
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
        "CREATE TABLE IF NOT EXISTS ActiveParking(Slot_Index INTEGER PRIMARY KEY, Registration_Number TEXT, Entry_Time INTEGER, Gate_Used INTEGER);"
        "CREATE TABLE IF NOT EXISTS WaitingList(Waiting_ID INTEGER PRIMARY KEY AUTOINCREMENT, Registration_Number TEXT, Gate_Used INTEGER);"
        "CREATE TABLE IF NOT EXISTS ParkingRecords(Record_ID INTEGER PRIMARY KEY AUTOINCREMENT, Registration_Number TEXT, Slot_Index INTEGER, Entry_Time INTEGER, Exit_Time INTEGER, Parking_Fee INTEGER, Paid INTEGER);"
        "CREATE TABLE IF NOT EXISTS WantedVehicles(Registration_Number TEXT PRIMARY KEY, Note TEXT);"
        "CREATE TABLE IF NOT EXISTS BlockedSlots(Slot_Index INTEGER PRIMARY KEY);");
}
void saveAll() {                       // after every change: memory -> database
    sql("BEGIN;DELETE FROM Vehicles;DELETE FROM ActiveParking;DELETE FROM WaitingList;DELETE FROM ParkingRecords;DELETE FROM WantedVehicles;DELETE FROM BlockedSlots;");
    for (auto& v : bst.all()) runSql("INSERT INTO Vehicles VALUES(?,?,?,?)", { v.id, v.owner, v.no, v.type });
    for (int i = 0; i < NSLOTS; i++)
        if (!occ[i].empty()) runSql("INSERT INTO ActiveParking VALUES(?,?,?,?)", { to_string(i), occ[i], to_string((long long)occTime[i]), to_string(occGate[i]) });
    for (auto& q : waitQ.items()) runSql("INSERT INTO WaitingList(Registration_Number,Gate_Used) VALUES(?,?)", { q.first, to_string(q.second) });
    for (Rec* p = head; p; p = p->next)
        runSql("INSERT INTO ParkingRecords(Registration_Number,Slot_Index,Entry_Time,Exit_Time,Parking_Fee,Paid) VALUES(?,?,?,?,?,?)",
            { p->no, to_string(p->slot), to_string((long long)p->in), to_string((long long)p->out), to_string(p->fee), p->paid ? "1" : "0" });
    for (auto& w : wanted) runSql("INSERT OR REPLACE INTO WantedVehicles VALUES(?,?)", { w.first, w.second });
    for (int i = 0; i < NSLOTS; i++) if (blocked[i]) runSql("INSERT INTO BlockedSlots VALUES(?)", { to_string(i) });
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
    for (auto& r : querySql("SELECT Registration_Number,Gate_Used FROM WaitingList ORDER BY Waiting_ID")) waitQ.enqueue(r[0], atoi(r[1].c_str()));
    for (auto& r : querySql("SELECT Registration_Number,Slot_Index,Entry_Time,Exit_Time,Parking_Fee,Paid FROM ParkingRecords ORDER BY Record_ID"))
        addRec({ r[0], atoi(r[1].c_str()), atoll(r[2].c_str()), atoll(r[3].c_str()), atoi(r[4].c_str()), r[5] == "1", 0 });
    for (auto& r : querySql("SELECT Registration_Number,Note FROM WantedVehicles")) wanted.push_back({ r[0], r[1] });
    for (auto& r : querySql("SELECT Slot_Index FROM BlockedSlots")) { int i = atoi(r[0].c_str()); if (i >= 0 && i < NSLOTS) blocked[i] = true; }
}

// ---------- operations ----------
// Returns an alert message if this vehicle number is on the wanted list, otherwise "".
string wantedAlert(const string& no) {
    for (auto& w : wanted) if (w.first == no)
        return "WANTED VEHICLE: " + no + (w.second.empty() ? "" : "\nNote: " + w.second) + "\nPlease inform security immediately. Operation stopped.";
    return "";
}

string registerVehicle(string owner, string no, string type) {
    no = norm(no);
    if (owner.empty() || no.empty() || (type != "car" && type != "bike")) return "Invalid input.";
    if (bst.find(no)) return "This vehicle number is already registered.";
    char b[10]; snprintf(b, 10, "V%03d", seqNo++);
    bst.insert({ b, owner, no, type });
    undoSt.push({ 'R', no, 0, 0, 0 });
    saveAll();
    return string("Registered. Unique ID: ") + b;
}
string deleteVehicle(string id) {
    for (auto& v : bst.all()) if (v.id == id) {
        if (slotOf(v.no) >= 0) return "Vehicle is currently parked. Please exit it first.";
        waitQ.remove(v.no); bst.remove(v.no); saveAll(); return "Vehicle deleted.";
    }
    return "Vehicle ID not found.";
}
string searchVehicle(string no) {
    no = norm(no);
    string w = wantedAlert(no); if (!w.empty()) return w;
    Vehicle* v = bst.find(no);          // BST search
    if (!v) return "Not found.";
    return "ID: " + v->id + "\nOwner: " + v->owner + "\nType: " + v->type;
}

// Assign the nearest free slot (Graph + BFS). Returns the message, or "" if no slot is free.
string assignSlot(Vehicle* v, int gate, bool fromQueue = false) {
    vector<int> p = bfs(gate - 1, v->type == "car");
    if (p.empty()) return "";
    int s = p.back() - 6;
    occ[s] = v->no; occTime[s] = time(0); occGate[s] = gate;
    undoSt.push({ fromQueue ? 'Q' : 'E', v->no, s, gate, 0 });
    string r = v->no + ": slot assigned " + slotName(s) + " (" + to_string(p.size() - 1) + " steps)\nShortest path: ";
    for (size_t i = 0; i < p.size(); i++) r += nodeName(p[i]) + (i + 1 < p.size() ? " -> " : "");
    return r;
}
string doEntry(int gate, string no) {
    no = norm(no);
    string w = wantedAlert(no); if (w.size()) return w;
    Vehicle* v = bst.find(no);
    if (!v) return "Vehicle is not registered. Please register it through the admin.";
    if (slotOf(no) >= 0) return "This vehicle is already in slot " + slotName(slotOf(no)) + ".";
    if (waitQ.contains(no)) return "This vehicle is already in the waiting queue.";
    string r = assignSlot(v, gate);
    if (r.empty()) { waitQ.enqueue(no, gate); saveAll(); return "All slots of this type are full. You have been added to the waiting queue."; }
    saveAll(); return r;
}
string doExit(string no) {
    no = norm(no);
    string w = wantedAlert(no); if (w.size()) return w;
    int s = slotOf(no);
    if (s < 0) return "Verification failed: this vehicle is not in any active slot.";
    Vehicle* v = bst.find(no);
    time_t now = time(0);
    int hrs = max(1, (int)((now - occTime[s] + UNIT - 1) / UNIT)), fee = hrs * rateOf(v ? v->type : "car");
    addRec({ no, s, occTime[s], now, fee, false, 0 });             // Linked List: history record
    undoSt.push({ 'X', no, s, occGate[s], occTime[s] });
    occ[s] = "";
    string r = "Verified. Slot " + slotName(s) + " is now free.\nParking time: " + to_string(hrs) + " hr. Fee: Rs " + to_string(fee) + " (Unpaid).";
    string wn; int wg;
    if (waitQ.dequeueType(isCarSlot(s), wn, wg)) r += "\n\nNext vehicle from the waiting queue:\n" + assignSlot(bst.find(wn), wg, true);   // Queue: dequeue
    saveAll(); return r;
}
string leaveQueue(string no) { no = norm(no); string r = waitQ.remove(no) ? "Removed from the queue." : "This vehicle is not in the queue."; saveAll(); return r; }

string parkedHtml(bool admin) {
    string h = "<div class=card><h2>Currently parked</h2><table><tr><th>Vehicle</th><th>Slot</th><th>Since</th><th>Bill now</th></tr>";
    for (int i = 0; i < NSLOTS; i++) if (!occ[i].empty()) {
        Vehicle* v = bst.find(occ[i]); int hrs = max(1, (int)((time(0) - occTime[i] + UNIT - 1) / UNIT));
        h += "<tr><td>" + esc(occ[i]) + "</td><td>" + slotName(i) + "</td><td>" + tstr(occTime[i]) + "</td><td>Rs " + to_string(hrs * rateOf(v ? v->type : "car")) + "</td></tr>";
    }
    h += "</table></div><div class=card><h2>Waiting queue (FIFO)</h2>"; int n = 1;
    for (auto& q : waitQ.items()) h += to_string(n++) + ". " + esc(q.first) + (admin ? " <a href='/a/qremove?no=" + q.first + "'>[remove]</a>" : "") + "<br>";
    return h + (n == 1 ? "(empty)" : "") + "</div>";
}
string historyHtml(const string& sortBy, bool admin) {
    vector<Rec> v = recsCopy();
    if (!admin) {
        if (sortBy == "no") bubbleSort(v, gtNo); else if (sortBy == "fee") bubbleSort(v, gtFee);
        else if (sortBy == "dur") insertionSort(v, gtDur); else insertionSort(v, gtIn);
    }
    string h = "<div class=card><h2>Parking history (Linked List)</h2>";
    if (!admin) h += "Sort by: <a href='/history?sort=in'>Entry time</a> | <a href='/history?sort=no'>Vehicle number</a> | <a href='/history?sort=dur'>Duration</a> | <a href='/history?sort=fee'>Fee</a>";
    h += "<table><tr><th>#</th><th>Vehicle</th><th>Slot</th><th>In</th><th>Out</th><th>Fee</th>" + string(admin ? "<th></th>" : "") + "</tr>"; int i = 1;
    for (auto& r : v) {
        h += "<tr><td>" + to_string(i) + "</td><td>" + esc(r.no) + "</td><td>" + slotName(r.slot) + "</td><td>" + tstr(r.in) + "</td><td>" + tstr(r.out) + "</td><td>Rs " + to_string(r.fee) + (r.paid ? " (Paid)" : " (Unpaid)") + "</td>";
        if (admin) h += "<td>" + string(r.paid ? "" : "<a href='/a/paid?i=" + to_string(i) + "'>[paid]</a> ") + "<a href='/a/delrec?i=" + to_string(i) + "'>[delete]</a></td>";
        h += "</tr>"; i++;
    }
    return h + "</table></div>";
}

string blockSlot(string s, bool on) {
    s = norm(s); int idx = -1;
    for (int i = 0; i < NSLOTS; i++) if (slotName(i) == s) idx = i;
    if (idx < 0) return "Invalid slot. Use A1 to D5.";
    if (on && !occ[idx].empty()) return "The slot is currently occupied.";
    blocked[idx] = on; saveAll();
    return on ? "Slot blocked for maintenance." : "Slot unblocked.";
}
string undoLast() {                                                // Stack: pop the latest operation and reverse it
    Op o; if (!undoSt.pop(o)) return "Nothing to undo.";
    if (o.kind == 'R') {
        if (slotOf(o.no) >= 0 || waitQ.contains(o.no)) return "Cannot undo: the vehicle is parked or waiting.";
        bst.remove(o.no); saveAll(); return "Registration undone.";
    }
    if (o.kind == 'E' || o.kind == 'Q') {
        if (occ[o.slot] != o.no) return "Cannot undo this entry.";
        occ[o.slot] = "";
        if (o.kind == 'Q') waitQ.enqueueFront(o.no, o.gate);       // goes back to the front of the queue
        saveAll(); return o.kind == 'Q' ? "Entry undone. The vehicle is back at the front of the queue." : "Entry undone.";
    }
    if (!occ[o.slot].empty()) return "Cannot undo: the slot now belongs to another vehicle.";
    occ[o.slot] = o.no; occTime[o.slot] = o.t; occGate[o.slot] = o.gate; removeLastRec();
    saveAll(); return "Exit undone.";
}
string reportHtml() {
    time_t now = time(0); tm today = *localtime(&now); int todayFee = 0, total = 0, unpaid = 0, cnt[4] = { 0, 0, 0, 0 };
    for (Rec* p = head; p; p = p->next) {
        total += p->fee; if (!p->paid) unpaid += p->fee; cnt[p->slot / 5]++;
        tm t = *localtime(&p->out); if (t.tm_yday == today.tm_yday && t.tm_year == today.tm_year) todayFee += p->fee;
    }
    for (int i = 0; i < NSLOTS; i++) if (!occ[i].empty()) cnt[i / 5]++;
    int top = max_element(cnt, cnt + 4) - cnt;
    return "Today's earnings: <b>Rs " + to_string(todayFee) + "</b><br>Total earnings: <b>Rs " + to_string(total) + "</b><br>Unpaid: <b>Rs " + to_string(unpaid) +
        "</b><br>Busiest level: <b>" + string(1, 'A' + top) + "</b> (A:" + to_string(cnt[0]) + " B:" + to_string(cnt[1]) + " C:" + to_string(cnt[2]) + " D:" + to_string(cnt[3]) + ")";
}
string toolsHtml() {
    string h = "<div class=card><h2>Wanted vehicles</h2><form action='/a/wanted_add'><input name=no placeholder='Vehicle number' required><input name=note placeholder='Note (optional)'><button>Mark as wanted</button></form>";
    for (size_t i = 0; i < wanted.size(); i++) h += "<div class='msg bad'>WANTED: " + esc(wanted[i].first) + " " + esc(wanted[i].second) + " <a href='/a/wanted_del?i=" + to_string(i) + "' style='color:#fff'>[remove]</a></div>";
    h += "</div><div class=card><h2>Block / unblock a slot (maintenance)</h2><form action='/a/block'><select name=slot>";
    for (int i = 0; i < NSLOTS; i++) h += "<option>" + slotName(i) + "</option>";
    h += "</select><select name=on><option value=1>Block</option><option value=0>Unblock</option></select><button>Apply</button></form></div>";
    Op o; string u = undoSt.peek(o) ? string("Undo last operation (") + (o.kind == 'R' ? "register" : o.kind == 'X' ? "exit" : "entry") + " of " + esc(o.no) + ")" : "Nothing to undo";
    h += "<div class=card><h2>Undo (Stack)</h2><a href='/a/undo'>[" + u + "]</a></div><div class=card><h2>Reports</h2>" + reportHtml() + "</div>";
    return h;
}

string gatePage(int g, const string& msg) {
    string n = to_string(g);
    // the welcome screen is shown only when the page is opened (for example by scanning the QR code), not after pressing a button
    string splash = msg.empty() ? "<div class=splash><div class=logo>&#127359;</div><h2>Smart Parking System</h2><p>Welcome! Loading the parking map...</p><div class=dots><span></span><span></span><span></span></div></div>" : "";
    return makePage(splash + "<div class=card><h2>Gate " + n + "</h2>" + box(msg) +
        "<form action='/act'><input type=hidden name=g value=" + n + "><input name=no placeholder='Vehicle number' required><br>"
        "<button name=a value=entry>Entry</button> <button name=a value=exit>Exit</button> <button name=a value=leave>Leave queue</button></form></div>" + mapHtml());
}

string adminPage(const string& msg) {
    string h = "<div class=card><h2>Admin</h2><a href='/a/logout'>[logout]</a>" + box(msg) +
        "<h3>Register vehicle</h3><form action='/a/register'><input name=owner placeholder='Owner name' required>"
        "<input name=no placeholder='Vehicle number' required><select name=type><option>car</option><option>bike</option></select>"
        "<button>Register</button></form>"
        "<h3>Registered vehicles (BST in-order)</h3><table><tr><th>ID</th><th>Owner</th><th>Number</th><th>Type</th><th></th></tr>";
    for (auto& v : bst.all()) h += "<tr><td>" + v.id + "</td><td>" + esc(v.owner) + "</td><td>" + esc(v.no) + "</td><td>" + v.type + "</td><td><a href='/a/delete?id=" + v.id + "'>[delete]</a></td></tr>";
    return makePage(h + "</table></div>" + toolsHtml() + parkedHtml(true) + historyHtml("", true));
}

// ---------- routing ----------
string route(const string& path, map<string, string>& q, bool& admin, bool& setCookie, bool& clearCookie) {
    if (path == "/") return makePage(mapHtml() + parkedHtml(false));
    if (path == "/history") return makePage(historyHtml(q["sort"], false));
    if (path == "/gate1" || path == "/gate2") return gatePage(path[5] - '0', "");
    if (path == "/act") {
        int g = atoi(q["g"].c_str()) == 2 ? 2 : 1;
        return gatePage(g, q["a"] == "entry" ? doEntry(g, q["no"]) : q["a"] == "exit" ? doExit(q["no"]) : leaveQueue(q["no"]));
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
        if (a == "paid") { markPaid(atoi(q["i"].c_str())); saveAll(); return adminPage("Marked as paid."); }
        if (a == "delrec") { removeRecAt(atoi(q["i"].c_str())); saveAll(); return adminPage("History record deleted."); }
        if (a == "wanted_add") { string n = norm(q["no"]); if (n.empty()) return adminPage("Enter a vehicle number."); wanted.push_back({ n, q["note"] }); saveAll(); return adminPage("Added to the wanted list."); }
        if (a == "wanted_del") { size_t i = (size_t)atoi(q["i"].c_str()); if (i < wanted.size()) wanted.erase(wanted.begin() + i); saveAll(); return adminPage("Removed from the wanted list."); }
        if (a == "block") return adminPage(blockSlot(q["slot"], q["on"] == "1"));
        if (a == "undo") return adminPage(undoLast());
        if (a == "qremove") return adminPage(leaveQueue(q["no"]));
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