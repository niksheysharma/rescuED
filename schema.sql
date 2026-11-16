-- RescuED Database Schema & Sample Map Data (Multi-Route Network)

DROP TABLE IF EXISTS saved_routes;
DROP TABLE IF EXISTS ambulances;
DROP TABLE IF EXISTS calls;
DROP TABLE IF EXISTS roads;
DROP TABLE IF EXISTS nodes;

-- 1. Nodes Table (Locations & Hospitals with 2D coordinates for A*)
CREATE TABLE nodes (
    id INTEGER PRIMARY KEY,
    type TEXT NOT NULL DEFAULT 'junction', -- 'junction' or 'hospital'
    x REAL NOT NULL,
    y REAL NOT NULL
);

-- 2. Roads Table (Undirected Edges with travel time & blockage status)
CREATE TABLE roads (
    u INTEGER NOT NULL,
    v INTEGER NOT NULL,
    travel_time INTEGER NOT NULL CHECK(travel_time > 0),
    is_blocked INTEGER NOT NULL DEFAULT 0 CHECK(is_blocked IN (0, 1)),
    PRIMARY KEY (u, v),
    FOREIGN KEY (u) REFERENCES nodes(id),
    FOREIGN KEY (v) REFERENCES nodes(id)
);

-- 3. Emergency Calls Table
CREATE TABLE calls (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    caller TEXT NOT NULL,
    node INTEGER NOT NULL,
    severity INTEGER NOT NULL CHECK(severity BETWEEN 1 AND 10),
    status TEXT NOT NULL DEFAULT 'pending', -- 'pending' or 'dispatched'
    FOREIGN KEY (node) REFERENCES nodes(id)
);

-- 4. Saved & Adaptive Routes Table
CREATE TABLE saved_routes (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    call_id INTEGER,
    start_node INTEGER,
    hospital_node INTEGER,
    path_str TEXT,
    total_time INTEGER,
    route_type TEXT,
    FOREIGN KEY (call_id) REFERENCES calls(id)
);

-- 5. Ambulances Table (Fleet Units for Emergency Multi-Dispatch)
CREATE TABLE ambulances (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    callsign TEXT NOT NULL,
    current_node INTEGER NOT NULL,
    status TEXT NOT NULL DEFAULT 'idle' CHECK(status IN ('idle', 'dispatched', 'returning')),
    assigned_call_id INTEGER DEFAULT NULL,
    type TEXT NOT NULL DEFAULT 'ALS', -- 'ALS' (Advanced Life Support) or 'BLS' (Basic Life Support)
    FOREIGN KEY (current_node) REFERENCES nodes(id),
    FOREIGN KEY (assigned_call_id) REFERENCES calls(id)
);

-- ============================================================
-- SAMPLE DATA: 16-Node City Grid with Multiple Overlapping Routes
-- Nodes 8, 10, and 13 are Hospitals
-- ============================================================

INSERT INTO nodes (id, type, x, y) VALUES
(1,  'junction', 0.0, 0.0),
(2,  'junction', 2.0, 1.0),
(3,  'junction', 4.0, 0.0),
(4,  'junction', 2.0, 3.0),
(5,  'junction', 5.0, 2.0),
(6,  'junction', 7.0, 0.0),
(7,  'junction', 6.0, 4.0),
(8,  'hospital', 9.0, 2.0),
(9,  'junction', 4.0, 6.0),
(10, 'hospital', 8.0, 6.0),
(11, 'junction', 1.0, 5.0),
(12, 'junction', 3.0, 8.0),
(13, 'hospital', 6.0, 8.0),
(14, 'junction', 11.0, 4.0),
(15, 'junction', 11.0, 1.0),
(16, 'junction', 8.0, 8.0);

-- Roads connecting nodes (Multiple paths to Hospitals 8, 10, and 13)
INSERT INTO roads (u, v, travel_time, is_blocked) VALUES
(1, 2, 3, 0),
(1, 3, 3, 0),
(2, 3, 2, 0),
(2, 4, 3, 0),
(2, 5, 4, 0),
(3, 5, 3, 0),
(3, 6, 4, 0),
(4, 5, 3, 0),
(4, 7, 4, 0),
(4, 9, 4, 0),
(5, 6, 3, 0),
(5, 7, 3, 0),
(5, 8, 4, 0),
(6, 8, 4, 0),
(7, 8, 5, 0),
(7, 10, 3, 0),
(9, 10, 4, 0),
(4, 11, 3, 0),
(9, 11, 3, 0),
(9, 12, 3, 0),
(11, 12, 4, 0),
(12, 13, 3, 0),
(7, 13, 4, 0),
(10, 13, 3, 0),
(7, 14, 5, 0),
(8, 14, 3, 0),
(10, 14, 3, 0),
(6, 15, 4, 0),
(8, 15, 3, 0),
(10, 16, 2, 0),
(13, 16, 2, 0),
(14, 16, 4, 0);

-- Sample Ambulance Fleet Units (Stationed across Hospitals and Key Junctions)
INSERT INTO ambulances (callsign, current_node, status, assigned_call_id, type) VALUES
('EMS-101 (Alpha)', 8, 'idle', NULL, 'ALS'),
('EMS-102 (Bravo)', 10, 'idle', NULL, 'BLS'),
('EMS-103 (Charlie)', 13, 'idle', NULL, 'ALS'),
('EMS-104 (Delta)', 5, 'idle', NULL, 'ALS'),
('EMS-105 (Echo)', 2, 'idle', NULL, 'BLS');

-- Sample Emergency Calls (Prioritized by Severity)
INSERT INTO calls (caller, node, severity, status) VALUES
('Rohan_Accident', 1, 9, 'pending'),
('Priya_Cardiac',  2, 10, 'pending'),
('Amit_Fracture',  4, 5, 'pending'),
('Vikram_Trauma',  11, 8, 'pending'),
('Sneha_Asthma',   12, 7, 'pending');
