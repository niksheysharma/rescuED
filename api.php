<?php
header('Content-Type: application/json');
header('Access-Control-Allow-Origin: *');
header('Access-Control-Allow-Methods: GET, POST, OPTIONS');
header('Access-Control-Allow-Headers: Content-Type');

if ($_SERVER['REQUEST_METHOD'] === 'OPTIONS') {
    exit;
}

$dbFile = __DIR__ . '/rescued.db';

if (!file_exists($dbFile)) {
    echo json_encode(['error' => 'rescued.db not found']);
    exit;
}

$db = new PDO('sqlite:' . $dbFile);
$db->setAttribute(PDO::ATTR_ERRMODE, PDO::ERRMODE_EXCEPTION);
$db->exec('PRAGMA busy_timeout = 2000;');

$action = $_GET['action'] ?? 'state';

function getNodeMap($db) {
    $nodesStmt = $db->query("SELECT id, type, x, y FROM nodes");
    $nodeMap = [];
    while ($row = $nodesStmt->fetch(PDO::FETCH_ASSOC)) {
        $nodeMap[(int)$row['id']] = [
            'id' => (int)$row['id'],
            'type' => $row['type'],
            'x' => (float)$row['x'],
            'y' => (float)$row['y']
        ];
    }
    return $nodeMap;
}

function getEnrichedAmbulances($db, $nodeMap) {
    $stmt = $db->query("
        SELECT 
            a.id, a.callsign, a.current_node, a.status, a.assigned_call_id, a.type,
            n.x AS current_x, n.y AS current_y,
            c.caller, c.node AS patient_node, c.severity,
            r.path_str, r.total_time, r.hospital_node
        FROM ambulances a
        LEFT JOIN nodes n ON a.current_node = n.id
        LEFT JOIN calls c ON a.assigned_call_id = c.id
        LEFT JOIN (
            SELECT call_id, path_str, total_time, hospital_node 
            FROM saved_routes 
            WHERE id IN (SELECT MAX(id) FROM saved_routes GROUP BY call_id)
        ) r ON a.assigned_call_id = r.call_id
        ORDER BY a.id ASC
    ");
    $raw = $stmt->fetchAll(PDO::FETCH_ASSOC);

    $units = [];
    foreach ($raw as $u) {
        $pathNodes = [];
        $waypoints = [];
        if (!empty($u['path_str'])) {
            $parts = explode('->', $u['path_str']);
            foreach ($parts as $p) {
                $nid = (int)trim($p);
                if ($nid > 0 && isset($nodeMap[$nid])) {
                    $pathNodes[] = $nid;
                    $waypoints[] = [
                        'node' => $nid,
                        'x' => $nodeMap[$nid]['x'],
                        'y' => $nodeMap[$nid]['y']
                    ];
                }
            }
        }

        $units[] = [
            'id' => (int)$u['id'],
            'callsign' => $u['callsign'],
            'current_node' => (int)$u['current_node'],
            'status' => $u['status'],
            'assigned_call_id' => $u['assigned_call_id'] ? (int)$u['assigned_call_id'] : null,
            'type' => $u['type'],
            'x' => isset($u['current_x']) ? (float)$u['current_x'] : 0.0,
            'y' => isset($u['current_y']) ? (float)$u['current_y'] : 0.0,
            'coords' => [
                'x' => isset($u['current_x']) ? (float)$u['current_x'] : 0.0,
                'y' => isset($u['current_y']) ? (float)$u['current_y'] : 0.0
            ],
            'call' => $u['assigned_call_id'] ? [
                'id' => (int)$u['assigned_call_id'],
                'caller' => $u['caller'],
                'patient_node' => (int)$u['patient_node'],
                'severity' => (int)$u['severity']
            ] : null,
            'route' => !empty($pathNodes) ? [
                'path_str' => $u['path_str'],
                'nodes' => $pathNodes,
                'waypoints' => $waypoints,
                'total_time' => (int)$u['total_time'],
                'hospital_node' => (int)$u['hospital_node']
            ] : null
        ];
    }
    return $units;
}

if ($action === 'state') {
    $version = (int)$db->query("PRAGMA data_version")->fetchColumn();
    $nodes = $db->query("SELECT * FROM nodes")->fetchAll(PDO::FETCH_ASSOC);
    $roads = $db->query("SELECT * FROM roads")->fetchAll(PDO::FETCH_ASSOC);
    $calls = $db->query("SELECT * FROM calls ORDER BY CASE WHEN status='pending' THEN 0 ELSE 1 END, severity DESC, id ASC")->fetchAll(PDO::FETCH_ASSOC);
    $routes = $db->query("SELECT * FROM saved_routes ORDER BY id DESC LIMIT 15")->fetchAll(PDO::FETCH_ASSOC);
    
    $nodeMap = [];
    foreach ($nodes as $n) {
        $nodeMap[(int)$n['id']] = ['id' => (int)$n['id'], 'type' => $n['type'], 'x' => (float)$n['x'], 'y' => (float)$n['y']];
    }
    $ambulances = getEnrichedAmbulances($db, $nodeMap);

    echo json_encode([
        'data_version' => $version,
        'nodes' => $nodes, 
        'roads' => $roads, 
        'calls' => $calls, 
        'routes' => $routes, 
        'ambulances' => $ambulances
    ]);
} 
elseif ($action === 'active_ambulances' || $action === 'ambulances') {
    $version = (int)$db->query("PRAGMA data_version")->fetchColumn();
    $nodeMap = getNodeMap($db);
    $ambulances = getEnrichedAmbulances($db, $nodeMap);
    echo json_encode([
        'ok' => true,
        'data_version' => $version,
        'ambulances' => $ambulances
    ]);
}
elseif ($action === 'add_call' && $_SERVER['REQUEST_METHOD'] === 'POST') {
    $data = json_decode(file_get_contents('php://input'), true);
    $stmt = $db->prepare("INSERT INTO calls (caller, node, severity, status) VALUES (?, ?, ?, 'pending')");
    $stmt->execute([$data['caller'], (int)$data['node'], (int)$data['severity']]);
    echo json_encode(['ok' => true, 'id' => $db->lastInsertId()]);
} 
elseif ($action === 'toggle_road' && $_SERVER['REQUEST_METHOD'] === 'POST') {
    $data = json_decode(file_get_contents('php://input'), true);
    $stmt = $db->prepare("UPDATE roads SET is_blocked = ? WHERE (u = ? AND v = ?) OR (u = ? AND v = ?)");
    $stmt->execute([(int)$data['blocked'], (int)$data['u'], (int)$data['v'], (int)$data['v'], (int)$data['u']]);
    echo json_encode(['ok' => true]);
} 
elseif ($action === 'update_time' && $_SERVER['REQUEST_METHOD'] === 'POST') {
    $data = json_decode(file_get_contents('php://input'), true);
    $stmt = $db->prepare("UPDATE roads SET travel_time = ? WHERE (u = ? AND v = ?) OR (u = ? AND v = ?)");
    $stmt->execute([(int)$data['travel_time'], (int)$data['u'], (int)$data['v'], (int)$data['v'], (int)$data['u']]);
    echo json_encode(['ok' => true]);
}
elseif ($action === 'update_ambulance' && $_SERVER['REQUEST_METHOD'] === 'POST') {
    $data = json_decode(file_get_contents('php://input'), true);
    $fields = [];
    $params = [];
    if (isset($data['status'])) {
        $fields[] = "status = ?";
        $params[] = $data['status'];
    }
    if (isset($data['current_node'])) {
        $fields[] = "current_node = ?";
        $params[] = (int)$data['current_node'];
    }
    if (array_key_exists('assigned_call_id', $data)) {
        $fields[] = "assigned_call_id = ?";
        $params[] = $data['assigned_call_id'] !== null ? (int)$data['assigned_call_id'] : null;
    }
    $params[] = (int)$data['id'];
    $sql = "UPDATE ambulances SET " . implode(", ", $fields) . " WHERE id = ?";
    $stmt = $db->prepare($sql);
    $stmt->execute($params);
    echo json_encode(['ok' => true]);
}
elseif ($action === 'release_ambulance' && $_SERVER['REQUEST_METHOD'] === 'POST') {
    $data = json_decode(file_get_contents('php://input'), true);
    $targetStatus = $data['status'] ?? 'idle'; // 'idle' or 'returning'
    $targetNode = isset($data['at_node']) ? (int)$data['at_node'] : null;
    if ($targetNode) {
        $stmt = $db->prepare("UPDATE ambulances SET status = ?, current_node = ?, assigned_call_id = NULL WHERE id = ?");
        $stmt->execute([$targetStatus, $targetNode, (int)$data['id']]);
    } else {
        $stmt = $db->prepare("UPDATE ambulances SET status = ?, assigned_call_id = NULL WHERE id = ?");
        $stmt->execute([$targetStatus, (int)$data['id']]);
    }
    echo json_encode(['ok' => true]);
}
