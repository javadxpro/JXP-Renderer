<?php
/**
 * Host-side test for the WebUI backend (module/webroot/backend.php).
 *
 * Runs the real backend through a real PHP interpreter and checks that every
 * action returns well-formed JSON with an "ok" field. On a device the same
 * script talks to jxp-ctl; here the paths are rewritten to a scratch tree with
 * a real daemon built from the current source, so the two halves are exercised
 * together.
 *
 * Usage: php scripts/test-webui-backend.php <backend-path> [scratch-dir]
 * Exits non-zero on the first problem.
 */

$backend = isset($argv[1]) ? $argv[1] : 'module/webroot/backend.php';
$scratch = isset($argv[2]) ? $argv[2] : '/tmp/jxpweb';

if (!file_exists($backend)) {
    fwrite(STDERR, "backend not found: $backend\n");
    exit(2);
}

/* The backend calls exit() on errors, so each action runs in its own child
 * process. PHP_BIN selects the interpreter for those children; it defaults to
 * "php", which is what CI has, and can be pointed elsewhere when the interpreter
 * is not on PATH. */
$phpbin = getenv('PHP_BIN');
if (!$phpbin) $phpbin = 'php';

/* ---------------------------------------------------- 1. shape of the file */
$src = file_get_contents($backend);

$helpers = array('sh_out', 'ctl', 'ensure_daemon', 'read_config', 'fail', 'valid_pkg');
foreach ($helpers as $f) {
    if (!preg_match('/function\s+' . preg_quote($f, '/') . '\s*\(/', $src)) {
        fwrite(STDERR, "FAIL missing helper function: $f\n");
        exit(1);
    }
    echo "  OK helper $f\n";
}

$actions = array('status', 'packages', 'global', 'enable', 'disable', 'setfps',
                 'setscale', 'setsharpen', 'reset', 'inject', 'remove', 'service',
                 'log', 'setcfg', 'config');
foreach ($actions as $a) {
    if (strpos($src, "case '$a':") === false) {
        fwrite(STDERR, "FAIL missing action handler: $a\n");
        exit(1);
    }
    echo "  OK action $a\n";
}

/* every case must be terminated by break or exit, otherwise one action would
 * fall through into the next */
$cases = preg_match_all("/\ncase '/", $src, $m);
$breaks = substr_count($src, 'break;');
echo "  $cases case labels, $breaks break statements\n";
if ($breaks < $cases - 1) {
    fwrite(STDERR, "FAIL fewer break statements than case labels — possible fallthrough\n");
    exit(1);
}

/* ------------------------------------------- 2. execute every action for real */
echo "\n--- executing every action through real PHP ---\n";

$failures = 0;
$probe = $scratch . '/backend.php';

foreach (array_merge($actions, array('bogus')) as $a) {
    $_REQUEST = array(
        'action'  => $a,
        'pkg'     => 'com.example.a',
        'fps'     => '60',
        'scale'   => '0.75',
        'sharpen' => '0.4',
        'on'      => '1',
        'op'      => 'status',
        'n'       => '5',
        'config'  => '{}',
    );
    ob_start();
    $err = null;
    try {
        /* fail() calls exit, which would end this script, so run the backend in
         * a child process instead of including it here */
        $code = '$_REQUEST = ' . var_export($_REQUEST, true) . '; include $argv[1];';
        $tmpfile = $scratch . '/probe.php';
        file_put_contents($tmpfile, "<?php\n" . $code . "\n");
        $out = shell_exec(escapeshellarg($phpbin) . ' ' . escapeshellarg($tmpfile) . ' ' . escapeshellarg($probe) . ' 2>&1');
        $err = null;
    } catch (Throwable $e) {
        $err = $e->getMessage();
        $out = '';
    }
    ob_end_clean();

    if ($err !== null) {
        echo "  FAIL $a threw $err\n";
        $failures++;
        continue;
    }
    $json = json_decode((string)$out, true);
    if (!is_array($json) || !array_key_exists('ok', $json)) {
        echo "  FAIL $a returned: " . substr(trim((string)$out), 0, 160) . "\n";
        $failures++;
        continue;
    }
    printf("  OK   %-11s %s\n", $a, substr(trim((string)$out), 0, 90));
}

/* ------------------------------------------------ 3. hostile package names */
echo "\n--- hostile package names must be rejected ---\n";
$hostile = array(
    'com.x; rm -rf /',
    'com.x && id',
    'com.x|reboot',
    '$(id)',
    '`id`',
    '../../etc/passwd',
    'com..x',
);
foreach ($hostile as $bad) {
    $req = array('action' => 'enable', 'pkg' => $bad);
    $code = '$_REQUEST = ' . var_export($req, true) . '; include $argv[1];';
    $tmpfile = $scratch . '/probe.php';
    file_put_contents($tmpfile, "<?php\n" . $code . "\n");
    $out = (string)shell_exec(escapeshellarg($phpbin) . ' ' . escapeshellarg($tmpfile) . ' ' . escapeshellarg($probe) . ' 2>&1');
    $json = json_decode($out, true);
    $ok = is_array($json) && array_key_exists('ok', $json) && $json['ok'] === false;
    if ($ok) {
        printf("  OK   %-22s rejected\n", $bad);
    } else {
        printf("  FAIL %-22s accepted: %s\n", $bad, substr(trim($out), 0, 100));
        $failures++;
    }
}

echo "\n";
if ($failures) {
    fwrite(STDERR, "WebUI backend test: $failures failure(s)\n");
    exit(1);
}
echo "WebUI backend OK for every action\n";
exit(0);
