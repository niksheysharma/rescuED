<?php
try {
    $dbPath = __DIR__ . DIRECTORY_SEPARATOR . 'rescued.db';
    echo "Testing DB path: $dbPath\n";
    $pdo = new PDO("sqlite:" . $dbPath);
    $pdo->setAttribute(PDO::ATTR_ERRMODE, PDO::ERRMODE_EXCEPTION);
    $stmt = $pdo->query("SELECT count(*) FROM nodes");
    $count = $stmt->fetchColumn();
    echo "Node count in rescued.db: " . $count . "\n";
    $ambStmt = $pdo->query("SELECT count(*) FROM ambulances");
    echo "Ambulances count in rescued.db: " . $ambStmt->fetchColumn() . "\n";
} catch (Exception $e) {
    echo "Error: " . $e->getMessage() . "\n";
}
