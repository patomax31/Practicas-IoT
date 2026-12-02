<?php

function crear_tablas_habitaciones(PDO $pdo): void
{
    $driver = $pdo->getAttribute(PDO::ATTR_DRIVER_NAME);

    if ($driver === 'sqlite') {
        $pdo->exec("CREATE TABLE IF NOT EXISTS habitaciones (
            numero INTEGER PRIMARY KEY,
            estado TEXT NOT NULL DEFAULT 'desocupado'
        )");
        $pdo->exec('CREATE TABLE IF NOT EXISTS habitacion_historial (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            numero INTEGER NOT NULL,
            estado TEXT NOT NULL,
            nombre TEXT NULL,
            uid TEXT NULL,
            creado_en TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
        )');
        $pdo->exec('CREATE TABLE IF NOT EXISTS configuracion_lector (
            id INTEGER PRIMARY KEY CHECK (id = 1),
            habitacion INTEGER NOT NULL DEFAULT 101
        )');
        $insert = $pdo->prepare("INSERT OR IGNORE INTO habitaciones (numero) VALUES (?)");
    } else {
        $pdo->exec("CREATE TABLE IF NOT EXISTS habitaciones (
            numero INT NOT NULL PRIMARY KEY,
            estado ENUM('ocupado','desocupado','no_molestar') NOT NULL DEFAULT 'desocupado'
        ) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4");
        $pdo->exec("CREATE TABLE IF NOT EXISTS habitacion_historial (
            id INT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
            numero INT NOT NULL,
            estado ENUM('ocupado','desocupado','no_molestar') NOT NULL,
            nombre VARCHAR(80) NULL,
            uid VARCHAR(20) NULL,
            creado_en TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
            INDEX idx_habitacion_creado (numero, creado_en)
        ) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4");
        $pdo->exec('CREATE TABLE IF NOT EXISTS configuracion_lector (
            id TINYINT UNSIGNED NOT NULL PRIMARY KEY,
            habitacion INT UNSIGNED NOT NULL DEFAULT 101
        ) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4');
        $insert = $pdo->prepare('INSERT IGNORE INTO habitaciones (numero) VALUES (?)');
    }

    foreach (range(101, 108) as $numero) {
        $insert->execute([$numero]);
    }

    $pdo->exec("UPDATE habitaciones SET estado = 'desocupado' WHERE estado = 'no_molestar'");
    $pdo->exec("UPDATE habitacion_historial SET estado = 'desocupado' WHERE estado = 'no_molestar'");

    if ($driver === 'sqlite') {
        $pdo->exec('INSERT OR IGNORE INTO configuracion_lector (id, habitacion) VALUES (1, 101)');
    } else {
        $pdo->exec('INSERT IGNORE INTO configuracion_lector (id, habitacion) VALUES (1, 101)');
    }
}

function procesar_api_habitaciones(PDO $pdo, string $accion, string $metodo): bool
{
    if ($accion === 'reader_room' && $metodo === 'GET') {
        out(200, ['habitacion' => obtener_habitacion_lector($pdo)]);
    }

    if ($accion === 'reader_room' && $metodo === 'POST') {
        $in = leer_json(4096);
        $numero = (int) ($in['room'] ?? 0);
        if (!in_array($numero, range(101, 108), true)) {
            out(400, ['error' => 'Habitación inválida']);
        }

        $q = $pdo->prepare('UPDATE configuracion_lector SET habitacion = ? WHERE id = 1');
        $q->execute([$numero]);
        out(200, ['ok' => true, 'habitacion' => $numero]);
    }

    if ($accion === 'rooms' && $metodo === 'GET') {
        out(200, $pdo->query('SELECT numero, estado FROM habitaciones ORDER BY numero')->fetchAll());
    }

    if ($accion === 'room_history' && $metodo === 'GET') {
        $numero = (int) ($_GET['room'] ?? 0);
        $timestamp = $pdo->getAttribute(PDO::ATTR_DRIVER_NAME) === 'sqlite'
            ? "CAST(strftime('%s', creado_en) AS INTEGER)"
            : 'UNIX_TIMESTAMP(creado_en)';
        $q = $pdo->prepare(
            'SELECT estado, nombre, uid, ' . $timestamp . ' AS ts
             FROM habitacion_historial
             WHERE numero = ?
             ORDER BY creado_en DESC, id DESC
             LIMIT 100'
        );
        $q->execute([$numero]);
        out(200, $q->fetchAll());
    }

    if ($accion === 'credential_status' && $metodo === 'GET') {
        $numero = (int) ($_GET['room'] ?? 0);
        if (!in_array($numero, range(101, 108), true)) {
            out(400, ['error' => 'Habitación inválida']);
        }

        $now = time();
        $q = $pdo->prepare(
            'SELECT uid, nombre, habitacion, checkin, checkout
             FROM personas
             WHERE habitacion = ?
             ORDER BY nombre'
        );
        $q->execute([$numero]);
        $credentials = $q->fetchAll();
        foreach ($credentials as &$credential) {
            $credential['habitacion'] = $credential['habitacion'] === null
                ? null
                : (int) $credential['habitacion'];
            $credential['checkin'] = $credential['checkin'] === null ? null : (int) $credential['checkin'];
            $credential['checkout'] = $credential['checkout'] === null ? null : (int) $credential['checkout'];
            $credential['activo'] = $credential['checkin'] !== null
                && $credential['checkout'] !== null
                && $credential['checkin'] <= $now
                && $now < $credential['checkout'];
            $credential['programable'] = $credential['checkin'] !== null
                && $credential['checkout'] !== null
                && $credential['checkin'] > 0
                && $now < $credential['checkout'];
        }

        out(200, ['now' => $now, 'credentials' => $credentials]);
    }

    if ($accion === 'room_access_history' && $metodo === 'GET') {
        $numero = (int) ($_GET['room'] ?? 0);
        $q = $pdo->prepare(
            'SELECT a.uid, COALESCE(NULLIF(a.nombre, \'\'), p.nombre, \'\') AS nombre,
                    a.ok, a.ts, a.habitacion
             FROM accesos a
             LEFT JOIN personas p ON p.uid = a.uid
             WHERE a.habitacion = ?
             ORDER BY a.ts DESC, a.id DESC
             LIMIT 100'
        );
        $q->execute([$numero]);
        $rows = $q->fetchAll();
        foreach ($rows as &$row) {
            $row['ok'] = (int) $row['ok'];
            $row['ts'] = (int) $row['ts'];
            $row['habitacion'] = (int) $row['habitacion'];
        }
        out(200, $rows);
    }

    if ($accion === 'room_state' && $metodo === 'POST') {
        $in = leer_json(4096);
        $numero = (int) ($in['room'] ?? 0);
        $estado = (string) ($in['estado'] ?? '');

        if (!in_array($numero, range(101, 108), true)
            || !in_array($estado, ['ocupado', 'desocupado'], true)) {
            out(400, ['error' => 'Datos inválidos']);
        }

        $pdo->beginTransaction();
        try {
            $pdo->prepare('UPDATE habitaciones SET estado = ? WHERE numero = ?')
                ->execute([$estado, $numero]);
            $pdo->prepare('INSERT INTO habitacion_historial (numero, estado) VALUES (?, ?)')
                ->execute([$numero, $estado]);
            $pdo->commit();
        } catch (Throwable $e) {
            $pdo->rollBack();
            throw $e;
        }

        out(200, ['ok' => true]);
    }

    return false;
}

function obtener_habitacion_lector(PDO $pdo): int
{
    $numero = (int) $pdo->query(
        'SELECT habitacion FROM configuracion_lector WHERE id = 1'
    )->fetchColumn();

    if (!in_array($numero, range(101, 108), true)) {
        out(500, ['error' => 'La habitación asignada al lector no es válida']);
    }

    return $numero;
}
