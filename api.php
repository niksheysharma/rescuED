<?php
header('Content-Type: application/json');
$dbFile = __DIR__ . '/rescued.db';

if (!file_exists($dbFile)) {
    echo json_encode(['error' => 'rescued.db not found']);
    exit;
}

$db = new PDO('sqlite:' . $dbFile);
$db->setAttribute(PDO::ATTR_ERRMODE, PDO::ERRMODE_EXCEPTION);
$db->exec('PRAGMA busy_timeout = 2000;');

$action = $_GET['action'] ?? 'state';

if ($action === 'state') {
    $nodes = $db->query("SELECT * FROM nodes")->fetchAll(PDO::FETCH_ASSOC);
    $roads = $db->query("SELECT * FROM roads")->fetchAll(PDO::FETCH_ASSOC);
    $calls = $db->query("SELECT * FROM calls ORDER BY CASE WHEN status='pending' THEN 0 ELSE 1 END, severity DESC, id ASC")->fetchAll(PDO::FETCH_ASSOC);
    $routes = $db->query("SELECT * FROM saved_routes ORDER BY id DESC LIMIT 15")->fetchAll(PDO::FETCH_ASSOC);
    $ambulances = [];
    try {
        $ambulances = $db->query("SELECT * FROM ambulances ORDER BY id ASC")->fetchAll(PDO::FETCH_ASSOC);
    } catch (Exception $e) {
        $ambulances = [];
    }
    echo json_encode(['nodes' => $nodes, 'roads' => $roads, 'calls' => $calls, 'routes' => $routes, 'ambulances' => $ambulances]);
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
    $stmt = $db->prepare("UPDATE ambulances SET status = ?, current_node = ? WHERE id = ?");
    $stmt->execute([$data['status'], (int)$data['current_node'], (int)$data['id']]);
    echo json_encode(['ok' => true]);
}
