#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <algorithm>
#include <climits>
#include <cmath>
#include <limits>
#include <cstdio>
#include <iomanip>
#include <sqlite3.h>

using namespace std;

const int INF = INT_MAX;
const char* DB_FILE = "rescued.db";

// ---------- Safe Input Helpers ----------
int readInt(const string& prompt) {
    int val;
    while (true) {
        cout << prompt;
        if (cin >> val) return val;
        cout << "Invalid input. Please enter a valid integer.\n";
        cin.clear();
        cin.ignore(numeric_limits<streamsize>::max(), '\n');
    }
}

string readLine(const string& prompt) {
    cout << prompt;
    string s;
    getline(cin >> ws, s);
    return s;
}

// ---------- 5.1 Call Queue ----------
struct Call {
    int id;
    string name;
    int node;
    int severity;
    int arrival;
};

struct CallCompare {
    bool operator()(const Call& a, const Call& b) const {
        if (a.severity != b.severity) return a.severity < b.severity; // Higher severity on top
        return a.arrival > b.arrival;                                 // Tie: earlier arrival on top
    }
};

typedef priority_queue<Call, vector<Call>, CallCompare> CallQueue;

// ---------- 5.1b Ambulance Fleet Module ----------
struct Ambulance {
    int id;
    string callsign;
    int currentNode;
    string status;       // "idle", "dispatched", "returning"
    int assignedCallId;  // 0 if none
    string type;         // "ALS", "BLS"
};

// ---------- 5.2 Graph Engine ----------
struct BlockedRoad {
    int u, v, w;
};

class Graph {
public:
    unordered_map<int, vector<pair<int, int>>> adj; // node -> (neighbor, travel time)
    unordered_set<int> hospitals;                   // O(1) lookup
    vector<BlockedRoad> blocked;                    // roads closed in the database
    unordered_map<int, pair<double, double>> coord; // node -> (x, y), used by A*
    double aStarScale = 0.0;                        // Cached scale for A* heuristic

    void clear() {
        adj.clear();
        hospitals.clear();
        blocked.clear();
        coord.clear();
        aStarScale = 0.0;
    }

    void addNode(int u) {
        if (!adj.count(u)) adj[u] = {};
    }

    void addRoad(int u, int v, int w) {
        addNode(u);
        addNode(v);
        adj[u].push_back({v, w});
        adj[v].push_back({u, w});
    }

    double euclid(int a, int b) const {
        auto itA = coord.find(a);
        auto itB = coord.find(b);
        if (itA == coord.end() || itB == coord.end()) return 0.0;
        double dx = itA->second.first - itB->second.first;
        double dy = itA->second.second - itB->second.second;
        return sqrt(dx * dx + dy * dy);
    }

    void computeScale() {
        double scale = 1e18;
        for (const auto& p : adj) {
            for (const auto& e : p.second) {
                double d = euclid(p.first, e.first);
                if (d > 1e-6) scale = min(scale, e.second / d);
            }
        }
        aStarScale = (scale == 1e18) ? 0.0 : scale;
    }

    void show() const {
        vector<int> nodes;
        for (const auto& p : adj) nodes.push_back(p.first);
        sort(nodes.begin(), nodes.end());
        for (int u : nodes) {
            cout << u << (hospitals.count(u) ? " [H]" : "") << " -> ";
            for (const auto& e : adj.at(u)) cout << e.first << "(" << e.second << "m) ";
            cout << "\n";
        }
        if (!blocked.empty()) {
            cout << "Blocked roads: ";
            for (const auto& b : blocked) cout << b.u << "-" << b.v << " ";
            cout << "\n";
        }
    }
};

// ---------- Database Layer ----------
sqlite3* db = nullptr;
int lastDataVersion = -1;

bool execSQL(const string& sql) {
    char* err = nullptr;
    if (sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err) != SQLITE_OK) {
        cout << "[DB error] " << (err ? err : "unknown") << "\n";
        sqlite3_free(err);
        return false;
    }
    return true;
}

void ensureRouteTable() {
    const char* sql =
        "CREATE TABLE IF NOT EXISTS saved_routes ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  call_id INTEGER,"
        "  start_node INTEGER,"
        "  hospital_node INTEGER,"
        "  path_str TEXT,"
        "  total_time INTEGER,"
        "  route_type TEXT,"
        "  FOREIGN KEY (call_id) REFERENCES calls(id)"
        ");";
    execSQL(sql);
}

// 5th Table: Ambulance Fleet table with multi-dispatch state
void ensureAmbulanceTable() {
    const char* sql =
        "CREATE TABLE IF NOT EXISTS ambulances ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  callsign TEXT NOT NULL,"
        "  current_node INTEGER NOT NULL,"
        "  status TEXT NOT NULL DEFAULT 'idle' CHECK(status IN ('idle', 'dispatched', 'returning')),"
        "  assigned_call_id INTEGER DEFAULT NULL,"
        "  type TEXT NOT NULL DEFAULT 'ALS',"
        "  FOREIGN KEY (current_node) REFERENCES nodes(id),"
        "  FOREIGN KEY (assigned_call_id) REFERENCES calls(id)"
        ");";
    execSQL(sql);

    // Schema migration check: ensure assigned_call_id column exists
    sqlite3_stmt* checkCol = nullptr;
    bool hasAssignedCallCol = false;
    if (sqlite3_prepare_v2(db, "PRAGMA table_info(ambulances)", -1, &checkCol, nullptr) == SQLITE_OK) {
        while (sqlite3_step(checkCol) == SQLITE_ROW) {
            const unsigned char* colName = sqlite3_column_text(checkCol, 1);
            if (colName && string((const char*)colName) == "assigned_call_id") {
                hasAssignedCallCol = true;
                break;
            }
        }
    }
    sqlite3_finalize(checkCol);

    if (!hasAssignedCallCol) {
        execSQL("ALTER TABLE ambulances ADD COLUMN assigned_call_id INTEGER DEFAULT NULL;");
    }

    sqlite3_stmt* checkSt = nullptr;
    int count = 0;
    if (sqlite3_prepare_v2(db, "SELECT count(*) FROM ambulances", -1, &checkSt, nullptr) == SQLITE_OK) {
        if (sqlite3_step(checkSt) == SQLITE_ROW) count = sqlite3_column_int(checkSt, 0);
    }
    sqlite3_finalize(checkSt);

    if (count == 0) {
        const char* seedSql =
            "INSERT INTO ambulances (callsign, current_node, status, assigned_call_id, type) VALUES "
            "('EMS-101 (Alpha)', 8, 'idle', NULL, 'ALS'),"
            "('EMS-102 (Bravo)', 10, 'idle', NULL, 'BLS'),"
            "('EMS-103 (Charlie)', 13, 'idle', NULL, 'ALS'),"
            "('EMS-104 (Delta)', 5, 'idle', NULL, 'ALS'),"
            "('EMS-105 (Echo)', 2, 'idle', NULL, 'BLS');";
        execSQL(seedSql);
    }
}

// Ensure 5-6 extended nodes (Nodes 11 to 16) and roads are populated
void ensureExtendedNodesAndRoads() {
    sqlite3_stmt* st = nullptr;
    bool hasNode11 = false;
    if (sqlite3_prepare_v2(db, "SELECT count(*) FROM nodes WHERE id = 11", -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int(st, 0) > 0) {
            hasNode11 = true;
        }
    }
    sqlite3_finalize(st);

    if (!hasNode11) {
        const char* nodesSql =
            "INSERT OR IGNORE INTO nodes (id, type, x, y) VALUES "
            "(11, 'junction', 1.0, 5.0),"
            "(12, 'junction', 3.0, 8.0),"
            "(13, 'hospital', 6.0, 8.0),"
            "(14, 'junction', 11.0, 4.0),"
            "(15, 'junction', 11.0, 1.0),"
            "(16, 'junction', 8.0, 8.0);";
        execSQL(nodesSql);

        const char* roadsSql =
            "INSERT OR IGNORE INTO roads (u, v, travel_time, is_blocked) VALUES "
            "(4, 11, 3, 0),"
            "(9, 11, 3, 0),"
            "(9, 12, 3, 0),"
            "(11, 12, 4, 0),"
            "(12, 13, 3, 0),"
            "(7, 13, 4, 0),"
            "(10, 13, 3, 0),"
            "(7, 14, 5, 0),"
            "(8, 14, 3, 0),"
            "(10, 14, 3, 0),"
            "(6, 15, 4, 0),"
            "(8, 15, 3, 0),"
            "(10, 16, 2, 0),"
            "(13, 16, 2, 0),"
            "(14, 16, 4, 0);";
        execSQL(roadsSql);
    }
}

string pathToString(const vector<int>& path) {
    stringstream ss;
    for (size_t i = 0; i < path.size(); i++) {
        ss << path[i];
        if (i + 1 < path.size()) ss << " -> ";
    }
    return ss.str();
}

void saveRouteToDB(int callId, int src, int hosp, const vector<int>& path, int totalTime, const string& type) {
    sqlite3_stmt* st = nullptr;
    const char* sql = "INSERT INTO saved_routes (call_id, start_node, hospital_node, path_str, total_time, route_type) "
                      "VALUES (?1, ?2, ?3, ?4, ?5, ?6)";
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) == SQLITE_OK) {
        string pStr = pathToString(path);
        sqlite3_bind_int(st, 1, callId);
        sqlite3_bind_int(st, 2, src);
        sqlite3_bind_int(st, 3, hosp);
        sqlite3_bind_text(st, 4, pStr.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 5, totalTime);
        sqlite3_bind_text(st, 6, type.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(st);
    }
    sqlite3_finalize(st);
}

void showSavedRoutesFromDB() {
    sqlite3_stmt* st = nullptr;
    const char* sql = "SELECT id, call_id, start_node, hospital_node, path_str, total_time, route_type FROM saved_routes ORDER BY id DESC LIMIT 15";
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) != SQLITE_OK) return;

    cout << "\n--- Stored Routes in SQL Database (Last 15) ---\n";
    bool found = false;
    while (sqlite3_step(st) == SQLITE_ROW) {
        found = true;
        int id = sqlite3_column_int(st, 0);
        int callId = sqlite3_column_int(st, 1);
        int src = sqlite3_column_int(st, 2);
        int hosp = sqlite3_column_int(st, 3);
        const char* pStr = (const char*)sqlite3_column_text(st, 4);
        int t = sqlite3_column_int(st, 5);
        const char* rType = (const char*)sqlite3_column_text(st, 6);

        cout << "  [Route #" << id << " | Call #" << callId << " | " << (rType ? rType : "") << "] "
             << "From " << src << " to Hosp " << hosp << ": " << (pStr ? pStr : "")
             << " (" << t << " min)\n";
    }
    if (!found) cout << "  No routes recorded yet.\n";
    sqlite3_finalize(st);
}

// Ambulance Table Helpers
vector<Ambulance> loadAmbulancesFromDB() {
    vector<Ambulance> list;
    sqlite3_stmt* st = nullptr;
    const char* sql = "SELECT id, callsign, current_node, status, assigned_call_id, type FROM ambulances ORDER BY id ASC";
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            Ambulance a;
            a.id = sqlite3_column_int(st, 0);
            const unsigned char* cs = sqlite3_column_text(st, 1);
            a.callsign = cs ? (const char*)cs : "";
            a.currentNode = sqlite3_column_int(st, 2);
            const unsigned char* stat = sqlite3_column_text(st, 3);
            a.status = stat ? (const char*)stat : "idle";
            a.assignedCallId = (sqlite3_column_type(st, 4) != SQLITE_NULL) ? sqlite3_column_int(st, 4) : 0;
            const unsigned char* tp = sqlite3_column_text(st, 5);
            a.type = tp ? (const char*)tp : "ALS";
            list.push_back(a);
        }
    }
    sqlite3_finalize(st);
    return list;
}

void showAmbulancesFromDB() {
    vector<Ambulance> list = loadAmbulancesFromDB();
    cout << "\n--- Emergency Ambulance Fleet Status (SQL Table: ambulances) ---\n";
    if (list.empty()) {
        cout << "  No ambulances recorded in fleet table.\n";
        return;
    }
    cout << "  ID | Callsign           | Stationed Node | Status      | Assigned Call | Type\n";
    cout << "  ---+--------------------+----------------+-------------+---------------+-----\n";
    for (const auto& a : list) {
        string callStr = (a.assignedCallId > 0) ? ("#" + to_string(a.assignedCallId)) : "--";
        printf("  %-2d | %-18s | Node %-9d | %-11s | %-13s | %s\n",
               a.id, a.callsign.c_str(), a.currentNode, a.status.c_str(), callStr.c_str(), a.type.c_str());
    }
}

bool updateAmbulanceStatus(int ambId, const string& newStatus, int newNode = -1, int assignedCall = -2) {
    sqlite3_stmt* st = nullptr;
    string sql = "UPDATE ambulances SET status = ?1";
    int paramIdx = 2;
    if (newNode != -1) sql += ", current_node = ?" + to_string(paramIdx++);
    if (assignedCall != -2) {
        if (assignedCall <= 0) sql += ", assigned_call_id = NULL";
        else sql += ", assigned_call_id = ?" + to_string(paramIdx++);
    }
    sql += " WHERE id = ?" + to_string(paramIdx);

    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, newStatus.c_str(), -1, SQLITE_TRANSIENT);
    int bindIdx = 2;
    if (newNode != -1) sqlite3_bind_int(st, bindIdx++, newNode);
    if (assignedCall > 0) sqlite3_bind_int(st, bindIdx++, assignedCall);
    sqlite3_bind_int(st, bindIdx, ambId);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

int insertAmbulance(const string& callsign, int node, const string& type) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "INSERT INTO ambulances (callsign, current_node, status, assigned_call_id, type) VALUES (?1, ?2, 'idle', NULL, ?3)", -1, &st, nullptr) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_text(st, 1, callsign.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, node);
    sqlite3_bind_text(st, 3, type.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return (int)sqlite3_last_insert_rowid(db);
}

bool insertNodeInDB(int id, const string& type, double x, double y) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO nodes (id, type, x, y) VALUES (?1, ?2, ?3, ?4)", -1, &st, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int(st, 1, id);
    sqlite3_bind_text(st, 2, type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(st, 3, x);
    sqlite3_bind_double(st, 4, y);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool insertRoadInDB(int u, int v, int travelTime) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO roads (u, v, travel_time, is_blocked) VALUES (?1, ?2, ?3, 0)", -1, &st, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int(st, 1, u);
    sqlite3_bind_int(st, 2, v);
    sqlite3_bind_int(st, 3, travelTime);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

int dataVersion() {
    sqlite3_stmt* st = nullptr;
    int v = -1;
    if (sqlite3_prepare_v2(db, "PRAGMA data_version", -1, &st, nullptr) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        v = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return v;
}

bool loadGraph(Graph& g) {
    g.clear();
    sqlite3_stmt* st = nullptr;

    if (sqlite3_prepare_v2(db, "SELECT id, type, x, y FROM nodes", -1, &st, nullptr) != SQLITE_OK)
        return false;
    while (sqlite3_step(st) == SQLITE_ROW) {
        int id = sqlite3_column_int(st, 0);
        const unsigned char* type = sqlite3_column_text(st, 1);
        g.addNode(id);
        g.coord[id] = {sqlite3_column_double(st, 2), sqlite3_column_double(st, 3)};
        if (type && string((const char*)type) == "hospital") g.hospitals.insert(id);
    }
    sqlite3_finalize(st);

    if (sqlite3_prepare_v2(db, "SELECT u, v, travel_time, is_blocked FROM roads", -1, &st, nullptr) != SQLITE_OK)
        return false;
    while (sqlite3_step(st) == SQLITE_ROW) {
        int u = sqlite3_column_int(st, 0);
        int v = sqlite3_column_int(st, 1);
        int w = sqlite3_column_int(st, 2);
        if (sqlite3_column_int(st, 3) == 1) g.blocked.push_back({u, v, w});
        else g.addRoad(u, v, w);
    }
    sqlite3_finalize(st);

    g.computeScale();
    return true;
}

void loadPendingCalls(CallQueue& pq) {
    pq = CallQueue();
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT id, caller, node, severity FROM calls WHERE status = 'pending'",
                           -1, &st, nullptr) != SQLITE_OK)
        return;
    while (sqlite3_step(st) == SQLITE_ROW) {
        Call c;
        c.id = sqlite3_column_int(st, 0);
        const unsigned char* nm = sqlite3_column_text(st, 1);
        c.name = nm ? (const char*)nm : "?";
        c.node = sqlite3_column_int(st, 2);
        c.severity = sqlite3_column_int(st, 3);
        c.arrival = c.id;
        pq.push(c);
    }
    sqlite3_finalize(st);
}

int insertCall(const string& name, int node, int severity) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "INSERT INTO calls (caller, node, severity) VALUES (?1, ?2, ?3)",
                           -1, &st, nullptr) != SQLITE_OK) {
        cout << "[DB error] " << sqlite3_errmsg(db) << "\n";
        return -1;
    }
    sqlite3_bind_text(st, 1, name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, node);
    sqlite3_bind_int(st, 3, severity);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return (int)sqlite3_last_insert_rowid(db);
}

void markDispatched(int callId) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "UPDATE calls SET status = 'dispatched' WHERE id = ?1", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int(st, 1, callId);
        sqlite3_step(st);
    }
    sqlite3_finalize(st);
}

bool setRoadBlocked(int u, int v, int blocked) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db,
            "UPDATE roads SET is_blocked = ?3 WHERE (u = ?1 AND v = ?2) OR (u = ?2 AND v = ?1)",
            -1, &st, nullptr) != SQLITE_OK)
        return false;
    sqlite3_bind_int(st, 1, u);
    sqlite3_bind_int(st, 2, v);
    sqlite3_bind_int(st, 3, blocked);
    sqlite3_step(st);
    sqlite3_finalize(st);
    return sqlite3_changes(db) > 0;
}

bool setTravelTime(int u, int v, int minutes) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db,
            "UPDATE roads SET travel_time = ?3 WHERE (u = ?1 AND v = ?2) OR (u = ?2 AND v = ?1)",
            -1, &st, nullptr) != SQLITE_OK)
        return false;
    sqlite3_bind_int(st, 1, u);
    sqlite3_bind_int(st, 2, v);
    sqlite3_bind_int(st, 3, minutes);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

bool addRoadDifficulty(int u, int v, int extraDifficultyMinutes) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db,
            "UPDATE roads SET travel_time = travel_time + ?3 WHERE (u = ?1 AND v = ?2) OR (u = ?2 AND v = ?1)",
            -1, &st, nullptr) != SQLITE_OK)
        return false;
    sqlite3_bind_int(st, 1, u);
    sqlite3_bind_int(st, 2, v);
    sqlite3_bind_int(st, 3, extraDifficultyMinutes);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE && sqlite3_changes(db) > 0;
}

bool initDatabase() {
    ifstream f("schema.sql");
    if (!f) {
        cout << "schema.sql not found in the current folder.\n";
        return false;
    }
    stringstream ss;
    ss << f.rdbuf();
    if (!execSQL(ss.str())) return false;
    ensureRouteTable();
    ensureAmbulanceTable();
    ensureExtendedNodesAndRoads();
    cout << "Database created from schema.sql with 16 nodes, 31 roads, and ambulance fleet\n";
    return true;
}

// ---------- 5.3 Shortest Path Engine (Strictly Bellman-Ford & A*, NO Dijkstra) ----------
void bellmanFord(const Graph& g, int src, unordered_map<int, int>& dist, unordered_map<int, int>& parent) {
    for (const auto& p : g.adj) {
        dist[p.first] = INF;
        parent[p.first] = -1;
    }
    dist[src] = 0;

    size_t V = g.adj.size();
    for (size_t pass = 1; pass < V; pass++) {
        bool changed = false;
        for (const auto& p : g.adj) {
            int u = p.first;
            if (dist[u] == INF) continue;
            for (const auto& e : p.second) {
                int v = e.first, w = e.second;
                if (dist[u] + w < dist[v]) {
                    dist[v] = dist[u] + w;
                    parent[v] = u;
                    changed = true;
                }
            }
        }
        if (!changed) break;
    }
}

vector<int> buildPath(const unordered_map<int, int>& parent, int dest) {
    vector<int> path;
    for (int x = dest; x != -1; x = parent.at(x)) path.push_back(x);
    reverse(path.begin(), path.end());
    return path;
}

// ---------- A* Search Algorithms ----------
bool useAStar = true;

// Point-to-Point A* Search between two arbitrary nodes
bool aStarPointToPoint(const Graph& g, int src, int dest, int& bestTime, vector<int>& path, int& expanded) {
    expanded = 0;
    if (!g.adj.count(src) || !g.adj.count(dest)) return false;
    if (src == dest) {
        bestTime = 0;
        path = {src};
        return true;
    }

    auto h = [&](int n) {
        return g.euclid(n, dest) * g.aStarScale;
    };

    unordered_map<int, int> dist, parent;
    for (const auto& p : g.adj) {
        dist[p.first] = INF;
        parent[p.first] = -1;
    }
    unordered_set<int> closed;
    priority_queue<pair<double, int>, vector<pair<double, int>>, greater<pair<double, int>>> open;

    dist[src] = 0;
    open.push({h(src), src});

    while (!open.empty()) {
        int u = open.top().second;
        open.pop();
        if (closed.count(u)) continue;
        closed.insert(u);
        expanded++;

        if (u == dest) {
            bestTime = dist[u];
            path = buildPath(parent, u);
            return true;
        }

        for (const auto& e : g.adj.at(u)) {
            int v = e.first, w = e.second;
            if (closed.count(v)) continue;
            if (dist[u] + w < dist[v]) {
                dist[v] = dist[u] + w;
                parent[v] = u;
                open.push({dist[v] + h(v), v});
            }
        }
    }
    return false;
}

// Multi-Target A* Search from src to closest hospital
bool aStarNearestHospital(const Graph& g, int src, int& bestHosp, int& bestTime, vector<int>& path, int& expanded) {
    expanded = 0;
    if (!g.adj.count(src) || g.hospitals.empty()) return false;

    auto h = [&](int n) {
        double best = 1e18;
        for (int hosp : g.hospitals) best = min(best, g.euclid(n, hosp));
        return best * g.aStarScale;
    };

    unordered_map<int, int> dist, parent;
    for (const auto& p : g.adj) {
        dist[p.first] = INF;
        parent[p.first] = -1;
    }
    unordered_set<int> closed;
    priority_queue<pair<double, int>, vector<pair<double, int>>, greater<pair<double, int>>> open;

    dist[src] = 0;
    open.push({h(src), src});

    while (!open.empty()) {
        int u = open.top().second;
        open.pop();
        if (closed.count(u)) continue;
        closed.insert(u);
        expanded++;

        if (g.hospitals.count(u)) {
            bestHosp = u;
            bestTime = dist[u];
            path = buildPath(parent, u);
            return true;
        }
        for (const auto& e : g.adj.at(u)) {
            int v = e.first, w = e.second;
            if (closed.count(v)) continue;
            if (dist[u] + w < dist[v]) {
                dist[v] = dist[u] + w;
                parent[v] = u;
                open.push({dist[v] + h(v), v});
            }
        }
    }
    return false;
}

bool nearestHospital(const Graph& g, int src, int& bestHosp, int& bestTime, vector<int>& path) {
    if (useAStar) {
        int expanded = 0;
        bool ok = aStarNearestHospital(g, src, bestHosp, bestTime, path, expanded);
        cout << "[A*] nodes expanded: " << expanded << "\n";
        return ok;
    }
    cout << "[Bellman-Ford]\n";
    if (!g.adj.count(src)) return false;
    unordered_map<int, int> dist, parent;
    bellmanFord(g, src, dist, parent);

    bestHosp = -1;
    bestTime = INF;
    for (int h : g.hospitals) {
        if (dist.count(h) && dist[h] < bestTime) {
            bestTime = dist[h];
            bestHosp = h;
        }
    }
    if (bestHosp == -1) return false;
    path = buildPath(parent, bestHosp);
    return true;
}

void printRoute(const vector<int>& path, int time) {
    cout << "Route: " << pathToString(path) << "\nTravel time: " << time << " min\n";
}

void generateAndSaveAlternativeRoutes(Graph g, int callId, int src) {
    cout << "\n--- Computing Multiple Route Options (Stored to SQL) ---\n";
    for (int k = 1; k <= 3; k++) {
        int hosp, t;
        vector<int> path;
        if (!nearestHospital(g, src, hosp, t, path)) {
            if (k == 1) cout << "No hospital reachable from node " << src << ".\n";
            break;
        }
        string label = (k == 1) ? "Primary_Best" : "Alternative_" + to_string(k - 1);
        cout << "Option " << k << " (" << label << "): " << pathToString(path)
             << " -> Hosp " << hosp << " (" << t << " min)\n";
        saveRouteToDB(callId, src, hosp, path, t, label);

        if (path.size() >= 2) {
            int u = path[0], v = path[1];
            auto& uList = g.adj[u];
            auto& vList = g.adj[v];
            uList.erase(remove_if(uList.begin(), uList.end(), [&](const pair<int, int>& e) { return e.first == v; }), uList.end());
            vList.erase(remove_if(vList.begin(), vList.end(), [&](const pair<int, int>& e) { return e.first == u; }), vList.end());
        } else {
            break;
        }
    }
}

// ---------- 5.4 Dispatch Coordinator & Adaptive Rerouting ----------
struct ActiveRoute {
    bool valid = false;
    int callId = -1;
    int currentPos = -1;
    int destHosp = -1;
    vector<int> path;
    int time = 0;
    int assignedAmbId = -1;
    string assignedAmbCallsign = "";
};

struct DispatchResult {
    bool success = false;
    int ambulanceId = -1;
    string ambulanceCallsign = "";
    int ambulanceStartNode = -1;
    int callId = -1;
    string callerName = "";
    int patientNode = -1;
    int severity = 0;
    int hospitalNode = -1;
    int etaToPatient = INF;
    int etaPatientToHosp = INF;
    int totalMissionTime = INF;
    vector<int> pathAmbToPatient;
    vector<int> pathPatientToHosp;
    vector<int> fullCompositeRoute;
};

// Dispatch Coordinator: evaluates multiple idle ambulances using A* and assigns the optimal unit
DispatchResult dispatchCoordinator(const Graph& g, const Call& c) {
    DispatchResult res;
    res.callId = c.id;
    res.callerName = c.name;
    res.patientNode = c.node;
    res.severity = c.severity;

    vector<Ambulance> fleet = loadAmbulancesFromDB();
    vector<Ambulance> idleUnits;
    for (const auto& a : fleet) {
        if (a.status == "idle" || a.status == "available") {
            idleUnits.push_back(a);
        }
    }

    if (idleUnits.empty()) {
        cout << "\n[Dispatch Coordinator] ⚠️ NO IDLE AMBULANCES available in fleet!\n"
             << "All fleet units are currently on active missions or returning.\n";
        return res;
    }

    cout << "\n=================================================================\n";
    cout << "🚑 [DISPATCH COORDINATOR: A* MULTI-FLEET ALLOCATION]\n";
    cout << "Emergency Incident: Call #" << c.id << " (" << c.name << ")\n";
    cout << "Location: Node " << c.node << " | Triage Severity: " << c.severity << "/10\n";
    cout << "Evaluating " << idleUnits.size() << " idle fleet unit(s) using A* search...\n";
    cout << "-----------------------------------------------------------------\n";

    int bestAmbIdx = -1;
    int bestEta = INF;
    vector<int> bestAmbPath;
    int totalAStarNodesExpanded = 0;

    for (size_t i = 0; i < idleUnits.size(); i++) {
        int eta = INF;
        vector<int> p;
        int expanded = 0;
        bool reachable = aStarPointToPoint(g, idleUnits[i].currentNode, c.node, eta, p, expanded);
        totalAStarNodesExpanded += expanded;

        if (reachable) {
            cout << "  Candidate [" << idleUnits[i].callsign << "] (Node " << idleUnits[i].currentNode
                 << ", " << idleUnits[i].type << ") -> Path: " << pathToString(p)
                 << " | ETA: " << eta << " min (A* expanded: " << expanded << " nodes)\n";

            bool selectThis = false;
            if (eta < bestEta) {
                selectThis = true;
            } else if (eta == bestEta && bestAmbIdx != -1) {
                // Critical patient (severity >= 8): prioritize Advanced Life Support (ALS) units
                if (c.severity >= 8 && idleUnits[i].type == "ALS" && idleUnits[bestAmbIdx].type != "ALS") {
                    selectThis = true;
                }
            }

            if (selectThis) {
                bestEta = eta;
                bestAmbIdx = (int)i;
                bestAmbPath = p;
            }
        } else {
            cout << "  Candidate [" << idleUnits[i].callsign << "] (Node " << idleUnits[i].currentNode
                 << ") -> UNREACHABLE due to road closures\n";
        }
    }

    if (bestAmbIdx == -1) {
        cout << "[Coordinator] Patient node " << c.node << " cannot be reached by any idle ambulance.\n";
        return res;
    }

    // Evaluate optimal hospital destination from patient node using A*
    int destHosp = -1, hospEta = INF;
    vector<int> pathToHosp;
    int hospExpanded = 0;
    if (!aStarNearestHospital(g, c.node, destHosp, hospEta, pathToHosp, hospExpanded)) {
        cout << "[Coordinator] No hospital reachable from patient node " << c.node << "!\n";
        return res;
    }
    totalAStarNodesExpanded += hospExpanded;

    // Build the composite continuous mission route: Ambulance Base -> Patient -> Hospital
    vector<int> fullRoute = bestAmbPath;
    for (size_t j = 1; j < pathToHosp.size(); j++) {
        fullRoute.push_back(pathToHosp[j]);
    }

    res.success = true;
    res.ambulanceId = idleUnits[bestAmbIdx].id;
    res.ambulanceCallsign = idleUnits[bestAmbIdx].callsign;
    res.ambulanceStartNode = idleUnits[bestAmbIdx].currentNode;
    res.hospitalNode = destHosp;
    res.etaToPatient = bestEta;
    res.etaPatientToHosp = hospEta;
    res.totalMissionTime = bestEta + hospEta;
    res.pathAmbToPatient = bestAmbPath;
    res.pathPatientToHosp = pathToHosp;
    res.fullCompositeRoute = fullRoute;

    // Persist Allocation to SQLite
    updateAmbulanceStatus(res.ambulanceId, "dispatched", idleUnits[bestAmbIdx].currentNode, c.id);
    markDispatched(c.id);

    // Save full multi-dispatch route
    saveRouteToDB(c.id, res.ambulanceStartNode, destHosp, fullRoute, res.totalMissionTime, "MultiDispatch_Primary");

    cout << "-----------------------------------------------------------------\n";
    cout << "🎯 ALLOCATION OPTIMAL: Unit #" << res.ambulanceId << " [" << res.ambulanceCallsign << "]\n";
    cout << "  Phase 1 (Unit ➔ Patient): Node " << res.ambulanceStartNode << " ➔ " << c.node
         << " (" << res.etaToPatient << " min) via " << pathToString(bestAmbPath) << "\n";
    cout << "  Phase 2 (Patient ➔ Hospital): Node " << c.node << " ➔ Hospital " << destHosp
         << " (" << res.etaPatientToHosp << " min) via " << pathToString(pathToHosp) << "\n";
    cout << "  Full Mission Path: " << pathToString(fullRoute) << " [Total: " << res.totalMissionTime << " min]\n";
    cout << "  A* Search Efficiency: " << totalAStarNodesExpanded << " total graph nodes expanded across fleet evaluation\n";
    cout << "=================================================================\n";

    return res;
}

void refreshActiveRoute(const Graph& g, ActiveRoute& r, const string& reason = "map_change") {
    if (!r.valid) return;
    int hosp, t;
    vector<int> path;
    if (!nearestHospital(g, r.currentPos, hosp, t, path)) {
        cout << "[ALERT] No hospital reachable from current node " << r.currentPos << "!\n";
        r.valid = false;
        return;
    }
    if (path == r.path && t == r.time) {
        cout << "[Adaptive Check] Active route from node " << r.currentPos << " is still optimal (" << t << " min).\n";
        return;
    }
    cout << "\n>>> [ADAPTIVE REROUTE TRIGGERED] <<<\n";
    cout << "Reason: " << reason << "\n";
    cout << "Current Ambulance Position: Node " << r.currentPos << "\n";
    if (!r.path.empty()) {
        cout << "Old Remaining Route: " << pathToString(r.path) << " (" << r.time << " min)\n";
    }
    cout << "New Best Route:      " << pathToString(path) << " -> Hospital " << hosp << " (" << t << " min)\n";

    r.path = path;
    r.time = t;
    r.destHosp = hosp;
    saveRouteToDB(r.callId, r.currentPos, hosp, path, t, "Adaptive_" + reason);

    if (r.assignedAmbId != -1) {
        updateAmbulanceStatus(r.assignedAmbId, "dispatched", r.currentPos);
    }
}

void checkForDbChanges(Graph& g, CallQueue& pq, ActiveRoute& active) {
    int v = dataVersion();
    if (v == lastDataVersion) return;
    lastDataVersion = v;
    cout << "\n[DB change detected] Reloading map and calls...\n";
    loadGraph(g);
    loadPendingCalls(pq);
    refreshActiveRoute(g, active, "External_SQL_Edit");
}

void showPendingCalls(CallQueue pq) {
    if (pq.empty()) {
        cout << "Pending calls: none\n";
        return;
    }
    cout << "Pending calls (dispatch order):\n";
    while (!pq.empty()) {
        Call c = pq.top();
        pq.pop();
        cout << "  #" << c.id << " " << c.name << ", node " << c.node << ", severity " << c.severity << "\n";
    }
}

// ---------- Main Loop ----------
int main(int argc, char* argv[]) {
    if (sqlite3_open(DB_FILE, &db) != SQLITE_OK) {
        cout << "Cannot open " << DB_FILE << ": " << sqlite3_errmsg(db) << "\n";
        return 1;
    }
    sqlite3_busy_timeout(db, 2000);
    ensureRouteTable();
    ensureAmbulanceTable();
    ensureExtendedNodesAndRoads();

    if (argc > 1 && string(argv[1]) == "--init") {
        if (!initDatabase()) return 1;
    }

    Graph g;
    if (!loadGraph(g) || g.adj.empty()) {
        cout << "Database is missing or empty. Create it with:\n"
             << "    sqlite3 rescued.db < schema.sql\n"
             << "or run:  ./rescued --init\n";
        sqlite3_close(db);
        return 1;
    }

    CallQueue pq;
    loadPendingCalls(pq);
    lastDataVersion = dataVersion();
    ActiveRoute active;

    cout << "Loaded " << g.adj.size() << " locations, " << g.hospitals.size() << " hospitals, "
         << pq.size() << " pending calls from " << DB_FILE << "\n";

    while (true) {
        cout << "\n===== RescuED: Adaptive Emergency Dispatch =====\n"
             << "1. Add emergency call\n"
             << "2. Dispatch next call (A* Multi-Fleet Allocation & Routing)\n"
             << "3. Block a road\n"
             << "4. Unblock a road\n"
             << "5. Show map, pending calls & ambulance fleet\n"
             << "6. Switch algorithm (now: " << (useAStar ? "A*" : "Bellman-Ford") << ")\n"
             << "7. Set a road's exact travel time\n"
             << "8. Report difficulty/closure MID-ROUTE (Adaptive Reroute from node)\n"
             << "9. Show saved routes history from SQL database\n"
             << "10. View & Manage Ambulance Fleet (SQL table: ambulances)\n"
             << "11. Add a new Node and Road to map\n"
             << "12. Exit\n";

        int choice = readInt("Choice: ");
        checkForDbChanges(g, pq, active);

        if (choice == 1) {
            string name = readLine("Caller name: ");
            int node = readInt("Location node: ");
            int severity = readInt("Severity (1-10): ");
            if (!g.adj.count(node)) {
                cout << "Invalid node.\n";
                continue;
            }
            if (severity < 1 || severity > 10) {
                cout << "Severity must be between 1 and 10.\n";
                continue;
            }
            int id = insertCall(name, node, severity);
            if (id < 0) continue;
            pq.push(Call{id, name, node, severity, id});
            cout << "[Queued] Call #" << id << " " << name << ", node " << node
                 << ", severity " << severity << "\n";

        } else if (choice == 2) {
            if (pq.empty()) {
                cout << "No pending calls in queue.\n";
                continue;
            }
            Call c = pq.top();
            pq.pop();

            DispatchResult res = dispatchCoordinator(g, c);
            if (res.success) {
                active.valid = true;
                active.callId = res.callId;
                active.currentPos = res.patientNode;
                active.destHosp = res.hospitalNode;
                active.path = res.pathPatientToHosp;
                active.time = res.etaPatientToHosp;
                active.assignedAmbId = res.ambulanceId;
                active.assignedAmbCallsign = res.ambulanceCallsign;

                // Also calculate backup alternative routes from patient to hospitals
                generateAndSaveAlternativeRoutes(g, c.id, c.node);
            } else {
                cout << "Dispatch failed or no unit could reach patient. Call returned to queue.\n";
                pq.push(c);
            }

        } else if (choice == 3) {
            int u = readInt("Block road from node: ");
            int v = readInt("To node: ");
            if (setRoadBlocked(u, v, 1)) {
                cout << "[Blocked] Road " << u << "-" << v << " closed in DB.\n";
                loadGraph(g);
                refreshActiveRoute(g, active, "Road_Blocked_" + to_string(u) + "_" + to_string(v));
            } else {
                cout << "No such road " << u << "-" << v << "\n";
            }

        } else if (choice == 4) {
            int u = readInt("Unblock road from node: ");
            int v = readInt("To node: ");
            if (setRoadBlocked(u, v, 0)) {
                cout << "[Reopened] Road " << u << "-" << v << "\n";
                loadGraph(g);
                refreshActiveRoute(g, active, "Road_Reopened_" + to_string(u) + "_" + to_string(v));
            } else {
                cout << "No such road " << u << "-" << v << "\n";
            }

        } else if (choice == 5) {
            g.show();
            showPendingCalls(pq);
            showAmbulancesFromDB();
            if (active.valid) {
                cout << "Active Call #" << active.callId << " (Unit: " << active.assignedAmbCallsign
                     << ") currently at node " << active.currentPos
                     << " -> Route: " << pathToString(active.path) << " (" << active.time << " min)\n";
            }

        } else if (choice == 6) {
            useAStar = !useAStar;
            cout << "Algorithm is now " << (useAStar ? "A*" : "Bellman-Ford") << "\n";

        } else if (choice == 7) {
            int u = readInt("Road from node: ");
            int v = readInt("To node: ");
            int minutes = readInt("New travel time (minutes, > 0): ");
            if (minutes > 0 && setTravelTime(u, v, minutes)) {
                cout << "[Updated] Road " << u << "-" << v << " now takes " << minutes << " min\n";
                loadGraph(g);
                refreshActiveRoute(g, active, "Time_Changed");
            } else {
                cout << "Could not update road.\n";
            }

        } else if (choice == 8) {
            if (!active.valid) {
                cout << "No active dispatch right now! Dispatch a call (Option 2) first.\n";
                continue;
            }
            cout << "Current Active Route: " << pathToString(active.path) << " (" << active.time << " min)\n";
            int currNode = readInt("Enter current node you have reached on your route: ");
            if (!g.adj.count(currNode)) {
                cout << "Node does not exist on map.\n";
                continue;
            }
            active.currentPos = currNode;

            int nextNode = readInt("Enter the next node ahead where difficulty/closure happens: ");
            int diff = readInt("Enter difficulty level (0 = Completely Closed, or 1-10 = extra delay minutes): ");

            if (diff <= 0) {
                if (setRoadBlocked(currNode, nextNode, 1)) {
                    cout << "[SQL Updated] Road " << currNode << "-" << nextNode << " marked CLOSED.\n";
                } else {
                    cout << "Road " << currNode << "-" << nextNode << " not found.\n";
                    continue;
                }
            } else {
                if (addRoadDifficulty(currNode, nextNode, diff)) {
                    cout << "[SQL Updated] Added +" << diff << " difficulty/delay to road "
                         << currNode << "-" << nextNode << ".\n";
                } else {
                    cout << "Road " << currNode << "-" << nextNode << " not found.\n";
                    continue;
                }
            }

            loadGraph(g);
            active.path.clear();
            refreshActiveRoute(g, active, "MidRoute_Difficulty_At_Node_" + to_string(currNode));

        } else if (choice == 9) {
            showSavedRoutesFromDB();

        } else if (choice == 10) {
            cout << "\n--- Ambulance Fleet Management (SQL Table: ambulances) ---\n"
                 << "1. View all fleet units\n"
                 << "2. Add new ambulance unit\n"
                 << "3. Change ambulance status (idle / dispatched / returning)\n"
                 << "4. Release / complete mission (set returning or idle at destination)\n";
            int subChoice = readInt("Choice: ");
            if (subChoice == 1) {
                showAmbulancesFromDB();
            } else if (subChoice == 2) {
                string callsign = readLine("Enter callsign (e.g. EMS-106): ");
                int stNode = readInt("Enter station node: ");
                if (!g.adj.count(stNode)) {
                    cout << "Node does not exist on map.\n";
                    continue;
                }
                string tp = readLine("Enter type (ALS/BLS): ");
                int newId = insertAmbulance(callsign, stNode, tp);
                if (newId > 0) cout << "Ambulance " << callsign << " added successfully with ID #" << newId << ".\n";
                else cout << "Failed to add ambulance.\n";
            } else if (subChoice == 3) {
                int ambId = readInt("Enter ambulance ID: ");
                string newStatus = readLine("Enter new status (idle / dispatched / returning): ");
                int atNode = readInt("Enter new current node (-1 to keep unchanged): ");
                int assignedCall = readInt("Enter assigned call ID (0 for none, -2 to keep unchanged): ");
                if (updateAmbulanceStatus(ambId, newStatus, atNode, assignedCall)) {
                    cout << "Ambulance #" << ambId << " updated to " << newStatus << ".\n";
                } else {
                    cout << "Failed to update ambulance #" << ambId << ".\n";
                }
            } else if (subChoice == 4) {
                int ambId = readInt("Enter ambulance ID to release: ");
                int atNode = readInt("Enter destination hospital node reached: ");
                string retStatus = readLine("Set status to 'idle' or 'returning' (default 'idle'): ");
                if (retStatus != "returning") retStatus = "idle";
                if (updateAmbulanceStatus(ambId, retStatus, atNode, 0)) {
                    cout << "Ambulance #" << ambId << " mission completed! Unit stationed at Node " 
                         << atNode << " as '" << retStatus << "'.\n";
                } else {
                    cout << "Failed to release ambulance #" << ambId << ".\n";
                }
            } else {
                cout << "Invalid choice.\n";
            }

        } else if (choice == 11) {
            cout << "\n--- Add New Node to Map ---\n";
            int newNodeId = readInt("Enter new node ID: ");
            if (g.adj.count(newNodeId)) {
                cout << "Node ID " << newNodeId << " already exists!\n";
                continue;
            }
            string type = readLine("Enter node type ('junction' or 'hospital'): ");
            cout << "Enter X coordinate: ";
            double x; cin >> x;
            cout << "Enter Y coordinate: ";
            double y; cin >> y;
            if (insertNodeInDB(newNodeId, type, x, y)) {
                cout << "Node " << newNodeId << " inserted into SQL database.\n";
                int conn = readInt("How many roads to connect to this new node? ");
                for (int i = 0; i < conn; i++) {
                    int neighbor = readInt("Connect to existing node: ");
                    int travelTime = readInt("Travel time (minutes): ");
                    if (g.adj.count(neighbor) && travelTime > 0) {
                        insertRoadInDB(newNodeId, neighbor, travelTime);
                        cout << "Road " << newNodeId << " <-> " << neighbor << " added.\n";
                    } else {
                        cout << "Invalid neighbor node or travel time. Road skipped.\n";
                    }
                }
                loadGraph(g);
                cout << "Graph reloaded. Total locations now: " << g.adj.size() << ".\n";
            } else {
                cout << "Failed to insert node.\n";
            }

        } else if (choice == 12) {
            cout << "Goodbye.\n";
            break;
        } else {
            cout << "Invalid choice.\n";
        }
    }
    sqlite3_close(db);
    return 0;
}
