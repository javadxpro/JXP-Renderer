<?php
/**
 * JXP-Renderer WebUI backend bridge.
 *
 * Magisk's WebUI runs local PHP (built into the Magisk WebUI runtime). Every
 * request from the front-end posts an `action`; this script talks to the native
 * daemon (jxp-ctl) and falls back to reading the config file directly.
 *
 * All responses are JSON: { ok: bool, ... }
 */

header('Content-Type: application/json; charset=utf-8');
header('Cache-Control: no-store');

$MODDIR = '/data/adb/modules/jxp_renderer';
$CTL    = $MODDIR . '/bin/jxp-ctl';
$SVC    = $MODDIR . '/bin/jxp-service.sh';
$INJ    = $MODDIR . '/bin/jxp-inject.sh';
$CFG    = '/data/local/tmp/jxp_renderer/config.json';
$LOG    = '/data/local/tmp/jxp_renderer/daemon.log';

/** Run a shell command and return its combined output. */
function sh_out($cmd) {
    $out = shell_exec($cmd . ' 2>&1');
    return $out === null ? '' : $out;
}

/**
 * A package name is validated against /^[A-Za-z0-9._]+$/ before it ever reaches
 * this point, so it cannot contain shell metacharacters. Quoting it with
 * escapeshellarg() would be harmless in the shell but the daemon used to store
 * the quotes as part of the key — so we pass validated names bare. The daemon
 * also strips surrounding quotes, so both call styles work.
 */
function valid_pkg($pkg) {
    return preg_match('/^[A-Za-z0-9._]+$/', $pkg) === 1;
}

/** Talk to the daemon; returns '' if the daemon is not reachable. */
function ctl($args) {
    global $CTL;
    if (!file_exists($CTL)) return '';
    $out = shell_exec(escapeshellarg($CTL) . ' ' . $args . ' 2>/dev/null');
    return $out === null ? '' : trim($out);
}

function ensure_daemon() {
    global $CTL, $SVC;
    if (ctl('PING') !== 'PONG') {
        shell_exec('sh ' . escapeshellarg($SVC) . ' start >/dev/null 2>&1');
        usleep(400000);
    }
}

function read_config() {
    global $CFG;
    if (!file_exists($CFG)) return null;
    $txt = @file_get_contents($CFG);
    if ($txt === false) return null;
    $j = json_decode($txt, true);
    return is_array($j) ? $j : null;
}

function fail($msg, $extra = []) {
    echo json_encode(array_merge(['ok' => false, 'error' => $msg], $extra));
    exit;
}

$action = isset($_REQUEST['action']) ? $_REQUEST['action'] : 'status';

switch ($action) {

case 'status':
    ensure_daemon();
    $pong = ctl('PING');
    $cfg  = read_config();
    $targets = [];
    if ($cfg && isset($cfg['targets']) && is_array($cfg['targets'])) {
        foreach ($cfg['targets'] as $pkg => $t) {
            $targets[] = [
                'pkg'        => $pkg,
                'enabled'    => isset($t['enabled']) ? (bool)$t['enabled'] : true,
                'fps_on'     => isset($t['frame_pacing']['enabled']) ? (bool)$t['frame_pacing']['enabled'] : false,
                'target_fps' => isset($t['frame_pacing']['target_fps']) ? (int)$t['frame_pacing']['target_fps'] : 60,
                'scale_on'   => isset($t['resolution_scale']['enabled']) ? (bool)$t['resolution_scale']['enabled'] : false,
                'scale'      => isset($t['resolution_scale']['scale']) ? (float)$t['resolution_scale']['scale'] : 0.75,
                'sharpen_on' => isset($t['postfx']['enabled']) ? (bool)$t['postfx']['enabled'] : false,
                'sharpen'    => isset($t['postfx']['sharpen']) ? (float)$t['postfx']['sharpen'] : 0.4,
            ];
        }
    }
    echo json_encode([
        'ok'             => true,
        'daemon'         => ($pong === 'PONG'),
        'module'         => $MODDIR,
        'global_enabled' => isset($cfg['global']['enabled']) ? (bool)$cfg['global']['enabled'] : true,
        'log_level'      => isset($cfg['global']['log_level']) ? (int)$cfg['global']['log_level'] : 1,
        'defaults'       => isset($cfg['defaults']) ? $cfg['defaults'] : null,
        'targets'        => $targets,
    ]);
    break;

case 'packages':
    ensure_daemon();
    $raw = ctl('PKGS');
    $j = json_decode($raw, true);
    echo json_encode(['ok' => true, 'packages' => isset($j['packages']) ? $j['packages'] : []]);
    break;

case 'global':
    ensure_daemon();
    $on = (isset($_REQUEST['on']) && $_REQUEST['on'] == '1') ? '1' : '0';
    $r = ctl('GLOBAL ' . $on);
    echo json_encode(['ok' => $r === 'OK', 'reply' => $r]);
    break;

case 'enable':
    ensure_daemon();
    $pkg = isset($_REQUEST['pkg']) ? $_REQUEST['pkg'] : '';
    if (!valid_pkg($pkg)) fail('bad package name');
    $r = ctl('ENABLE ' . $pkg);
    echo json_encode(['ok' => $r === 'OK', 'reply' => $r]);
    break;

case 'disable':
    ensure_daemon();
    $pkg = isset($_REQUEST['pkg']) ? $_REQUEST['pkg'] : '';
    if (!valid_pkg($pkg)) fail('bad package name');
    $r = ctl('DISABLE ' . $pkg);
    echo json_encode(['ok' => $r === 'OK', 'reply' => $r]);
    break;

case 'setfps':
    ensure_daemon();
    $pkg = isset($_REQUEST['pkg']) ? $_REQUEST['pkg'] : '';
    $fps = isset($_REQUEST['fps']) ? (int)$_REQUEST['fps'] : 60;
    if (!valid_pkg($pkg)) fail('bad package name');
    if ($fps < 20)  $fps = 20;
    if ($fps > 240) $fps = 240;
    $r = ctl('FPS ' . $pkg . ' ' . $fps);
    echo json_encode(['ok' => $r === 'OK', 'reply' => $r]);
    break;

case 'setscale':
    ensure_daemon();
    $pkg = isset($_REQUEST['pkg']) ? $_REQUEST['pkg'] : '';
    $sc  = isset($_REQUEST['scale']) ? (float)$_REQUEST['scale'] : 0.75;
    if (!valid_pkg($pkg)) fail('bad package name');
    if ($sc < 0.25) $sc = 0.25;
    if ($sc > 1.0)  $sc = 1.0;
    $r = ctl('SCALE ' . $pkg . ' ' . $sc);
    echo json_encode(['ok' => $r === 'OK', 'reply' => $r]);
    break;

case 'setsharpen':
    ensure_daemon();
    $pkg = isset($_REQUEST['pkg']) ? $_REQUEST['pkg'] : '';
    $sh  = isset($_REQUEST['sharpen']) ? (float)$_REQUEST['sharpen'] : 0.4;
    if (!valid_pkg($pkg)) fail('bad package name');
    if ($sh < 0.0) $sh = 0.0;
    if ($sh > 1.0) $sh = 1.0;
    $r = ctl('SHARPEN ' . $pkg . ' ' . $sh);
    echo json_encode(['ok' => $r === 'OK', 'reply' => $r]);
    break;

case 'reset':
    ensure_daemon();
    $pkg = isset($_REQUEST['pkg']) ? $_REQUEST['pkg'] : '';
    if (!valid_pkg($pkg)) fail('bad package name');
    $r = ctl('RESET ' . $pkg);
    echo json_encode(['ok' => $r === 'OK', 'reply' => $r]);
    break;

case 'inject':
    global $INJ;
    $pkg = isset($_REQUEST['pkg']) ? $_REQUEST['pkg'] : '';
    if (!preg_match('/^[A-Za-z0-9._]+$/', $pkg)) fail('bad package name');
    $out = sh_out('sh ' . escapeshellarg($INJ) . ' ' . $pkg);
    echo json_encode(['ok' => strpos((string)$out, 'OK') !== false, 'output' => $out]);
    break;

case 'remove':
    global $INJ;
    $pkg = isset($_REQUEST['pkg']) ? $_REQUEST['pkg'] : '';
    if (!preg_match('/^[A-Za-z0-9._]+$/', $pkg)) fail('bad package name');
    $out = sh_out('sh ' . escapeshellarg($INJ) . ' ' . $pkg . ' remove');
    echo json_encode(['ok' => strpos((string)$out, 'OK') !== false, 'output' => $out]);
    break;

case 'service':
    global $SVC;
    $op = isset($_REQUEST['op']) ? $_REQUEST['op'] : 'status';
    if (!in_array($op, ['start', 'stop', 'restart', 'status'], true)) fail('bad op');
    $out = sh_out('sh ' . escapeshellarg($SVC) . ' ' . $op);
    echo json_encode(['ok' => true, 'output' => $out]);
    break;

case 'log':
    global $LOG;
    $n = isset($_REQUEST['n']) ? (int)$_REQUEST['n'] : 100;
    if ($n < 1)   $n = 1;
    if ($n > 500) $n = 500;
    $out = file_exists($LOG) ? sh_out('tail -n ' . $n . ' ' . escapeshellarg($LOG)) : '';
    echo json_encode(['ok' => true, 'log' => $out]);
    break;

case 'setcfg':
    ensure_daemon();
    $json = isset($_REQUEST['config']) ? $_REQUEST['config'] : '';
    if (strlen($json) > 200000) fail('config too large');
    $probe = json_decode($json, true);
    if (!is_array($probe)) fail('invalid JSON');
    $r = ctl('SET ' . escapeshellarg($json));
    echo json_encode(['ok' => $r === 'OK', 'reply' => $r]);
    break;

case 'config':
    $cfg = read_config();
    echo json_encode(['ok' => $cfg !== null, 'config' => $cfg]);
    break;

default:
    fail('unknown action');
}
