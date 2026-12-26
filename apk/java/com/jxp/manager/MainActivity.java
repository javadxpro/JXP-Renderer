package com.jxp.manager;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Iterator;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * JXP Manager — standalone APK front-end for the JXP-Renderer Magisk module.
 *
 * Talks to the module's existing tooling over a persistent root shell:
 *   /data/adb/modules/jxp_renderer/bin/jxp-ctl  (daemon protocol client)
 *   /data/adb/modules/jxp_renderer/bin/jxp-service.sh
 *
 * No AndroidX, no Gradle: compiled with javac against android.jar and packaged
 * with aapt2 + d8 + apksigner (see scripts/build-apk.sh).
 */
public class MainActivity extends Activity {

    private static final String MODDIR = "/data/adb/modules/jxp_renderer";
    private static final String CTL = MODDIR + "/bin/jxp-ctl";
    private static final String SVC = MODDIR + "/bin/jxp-service.sh";
    private static final String LOGFILE = "/data/local/tmp/jxp_renderer/daemon.log";

    private static final int C_BG = 0xFFF1F5F9;
    private static final int C_BAR = 0xFF0F172A;
    private static final int C_CARD = 0xFFFFFFFF;
    private static final int C_TITLE = 0xFF0F172A;
    private static final int C_TEXT = 0xFF334155;
    private static final int C_MUTED = 0xFF94A3B8;
    private static final int C_OK = 0xFF16A34A;
    private static final int C_BAD = 0xFFDC2626;
    private static final int C_ACCENT = 0xFF0EA5E9;

    // ---------------------------------------------------------------- state

    private static class Target {
        String pkg;
        boolean enabled;
        boolean fpsOn;
        int fps = 60;
        boolean scaleOn;
        double scale = 1.0;
        boolean sharpOn;
        double sharpen = 0.0;
    }

    /** One persistent root shell ("su"), one command at a time. */
    private static class Su {
        static class Res {
            int rc;
            StringBuilder out = new StringBuilder();
        }

        private Process proc;
        private BufferedReader rd;
        private OutputStreamWriter wr;
        private int seq = 0;
        String lastError = "";

        boolean open() {
            try {
                proc = Runtime.getRuntime().exec("su");
                rd = new BufferedReader(new InputStreamReader(proc.getInputStream()));
                wr = new OutputStreamWriter(proc.getOutputStream());
                return true;
            } catch (Exception e) {
                lastError = e.toString();
                return false;
            }
        }

        boolean alive() {
            if (proc == null) return false;
            try {
                proc.exitValue();
                return false;
            } catch (IllegalThreadStateException e) {
                return true;
            }
        }

        synchronized Res run(String cmd) {
            Res r = new Res();
            int n = ++seq;
            String tag = "JXPDONE" + n + "END";
            try {
                wr.write("(" + cmd + ") 2>&1; echo " + tag + "rc=$?\n");
                wr.flush();
                String line;
                while ((line = rd.readLine()) != null) {
                    if (line.startsWith(tag)) {
                        int i = line.indexOf("rc=");
                        if (i >= 0) {
                            try {
                                r.rc = Integer.parseInt(line.substring(i + 3).trim());
                            } catch (NumberFormatException nf) {
                                r.rc = -1;
                            }
                        }
                        break;
                    }
                    r.out.append(line).append('\n');
                }
                if (line == null) {
                    r.rc = -1;
                    r.out.append("no reply from su — Magisk prompt denied or closed?");
                }
            } catch (Exception e) {
                r.rc = -1;
                r.out.append(e.toString());
            }
            return r;
        }

        void close() {
            try {
                if (wr != null) wr.write("exit\n");
                if (wr != null) wr.flush();
            } catch (Exception ignore) {
                // shell may already be gone
            }
            if (proc != null) proc.destroy();
            proc = null;
        }
    }

    private Su su;
    private final ExecutorService pool = Executors.newSingleThreadExecutor();
    private final Handler ui = new Handler(Looper.getMainLooper());
    private boolean daemonUp = false;

    // ---------------------------------------------------------------- views

    private TextView dot;
    private TextView statusLine;
    private Switch globalSwitch;
    private Button startBtn;
    private LinearLayout cards;

    // ---------------------------------------------------------------- setup

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(buildUi());
        refresh();
    }

    @Override
    protected void onDestroy() {
        pool.shutdownNow();
        if (su != null) su.close();
        super.onDestroy();
    }

    private View buildUi() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(C_BG);

        LinearLayout bar = new LinearLayout(this);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setBackgroundColor(C_BAR);
        bar.setPadding(dp(16), dp(12), dp(16), dp(12));

        TextView title = new TextView(this);
        title.setText("JXP Manager");
        title.setTextColor(Color.WHITE);
        title.setTextSize(18);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        bar.addView(title, lpW(0, 1));

        TextView ver = new TextView(this);
        ver.setText("v" + versionName());
        ver.setTextColor(C_MUTED);
        ver.setTextSize(13);
        bar.addView(ver, lpW(ViewGroup.LayoutParams.WRAP_CONTENT, 0));

        root.addView(bar, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout header = card();
        header.setPadding(dp(16), dp(14), dp(16), dp(14));

        LinearLayout rowS = row();
        dot = new TextView(this);
        dot.setTextSize(16);
        dot.setTypeface(Typeface.DEFAULT_BOLD);
        rowS.addView(dot, lpW(ViewGroup.LayoutParams.WRAP_CONTENT, 0));

        statusLine = new TextView(this);
        statusLine.setTextSize(14);
        statusLine.setTextColor(C_TEXT);
        statusLine.setPadding(dp(8), 0, 0, 0);
        rowS.addView(statusLine, lpW(0, 1));
        header.addView(rowS, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        globalSwitch = new Switch(this);
        globalSwitch.setText("Global");
        globalSwitch.setTextColor(C_TEXT);
        header.addView(globalSwitch, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout btns = row();
        Button add = mkBtn("Add app");
        add.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showAddApp();
            }
        });
        btns.addView(add, lpW(0, 1));
        Button log = mkBtn("Log");
        log.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showLog();
            }
        });
        btns.addView(log, lpW(0, 1));
        header.addView(btns, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        startBtn = mkBtn("Start daemon");
        startBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                startDaemon();
            }
        });
        startBtn.setVisibility(View.GONE);
        header.addView(startBtn, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        root.addView(header, cardParams());

        ScrollView scroll = new ScrollView(this);
        cards = new LinearLayout(this);
        cards.setOrientation(LinearLayout.VERTICAL);
        cards.setPadding(dp(10), 0, dp(10), dp(20));
        scroll.addView(cards, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        root.addView(scroll, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        globalSwitch.setOnCheckedChangeListener(new android.widget.CompoundButton.OnCheckedChangeListener() {
            @Override
            public void onCheckedChanged(android.widget.CompoundButton b, boolean on) {
                setGlobal(on);
            }
        });
        return root;
    }

    // ---------------------------------------------------------------- ui kit

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }

    private LinearLayout.LayoutParams lpW(int w, int weight) {
        return new LinearLayout.LayoutParams(w,
                ViewGroup.LayoutParams.WRAP_CONTENT, weight);
    }

    private LinearLayout.LayoutParams lpM(int w, int h) {
        return new LinearLayout.LayoutParams(w, h);
    }

    private LinearLayout.LayoutParams cardParams() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.setMargins(dp(10), dp(8), dp(10), 0);
        return lp;
    }

    private LinearLayout card() {
        LinearLayout c = new LinearLayout(this);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setBackgroundResource(R.drawable.card_bg);
        return c;
    }

    private LinearLayout row() {
        LinearLayout r = new LinearLayout(this);
        r.setOrientation(LinearLayout.HORIZONTAL);
        r.setGravity(Gravity.CENTER_VERTICAL);
        return r;
    }

    private Button mkBtn(String t) {
        Button b = new Button(this);
        b.setText(t);
        b.setAllCaps(false);
        return b;
    }

    private TextView txt(String s, float size, int color, boolean bold) {
        TextView tv = new TextView(this);
        tv.setText(s);
        tv.setTextSize(size);
        tv.setTextColor(color);
        if (bold) tv.setTypeface(Typeface.DEFAULT_BOLD);
        return tv;
    }

    private void toast(String msg) {
        Toast.makeText(this, msg, Toast.LENGTH_LONG).show();
    }

    private String versionName() {
        try {
            return getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
        } catch (Exception e) {
            return "?";
        }
    }

    // ---------------------------------------------------------------- shell

    private boolean ensureSu() {
        if (su != null && su.alive()) return true;
        su = new Su();
        if (!su.open()) {
            postFail("Cannot launch su: " + su.lastError);
            return false;
        }
        return true;
    }

    /** Runs one jxp-ctl invocation; returns the trimmed reply ("OK"/"ERR …"/JSON). */
    private String ctl(String args) {
        Su.Res r = su.run(CTL + " " + args);
        String out = r.out.toString().trim();
        if (out.isEmpty()) return "ERR empty reply (rc=" + r.rc + ")";
        return out;
    }

    private void postFail(final String msg) {
        ui.post(new Runnable() {
            @Override
            public void run() {
                toast(msg);
            }
        });
    }

    private void act(final String ctlArgs) {
        pool.execute(new Runnable() {
            @Override
            public void run() {
                if (!ensureSu()) return;
                final String reply = ctl(ctlArgs);
                ui.post(new Runnable() {
                    @Override
                    public void run() {
                        toast(reply);
                    }
                });
                refresh();
            }
        });
    }

    private void setGlobal(final boolean on) {
        pool.execute(new Runnable() {
            @Override
            public void run() {
                if (!ensureSu()) return;
                ctl("GLOBAL " + (on ? "1" : "0"));
                refresh();
            }
        });
    }

    private void startDaemon() {
        pool.execute(new Runnable() {
            @Override
            public void run() {
                if (!ensureSu()) return;
                final Su.Res r = su.run("sh " + SVC + " start");
                ui.post(new Runnable() {
                    @Override
                    public void run() {
                        toast(r.out.toString().trim());
                    }
                });
                refresh();
            }
        });
    }

    // ---------------------------------------------------------------- data

    private void refresh() {
        pool.execute(new Runnable() {
            @Override
            public void run() {
                if (!ensureSu()) return;

                Su.Res mod = su.run("test -x " + CTL + " && echo yes || echo no");
                if (!"yes".equals(mod.out.toString().trim())) {
                    ui.post(new Runnable() {
                        @Override
                        public void run() {
                            renderOffline("JXP-Renderer module not found at " + MODDIR);
                        }
                    });
                    return;
                }

                boolean daemon = "PONG".equals(ctl("PING"));
                boolean global = false;
                List<Target> targets = new ArrayList<Target>();
                if (daemon) {
                    try {
                        JSONObject cfg = new JSONObject(ctl("GET"));
                        global = cfg.getJSONObject("global").optBoolean("enabled", false);
                        JSONObject tg = cfg.optJSONObject("targets");
                        if (tg != null) {
                            Iterator<String> it = tg.keys();
                            while (it.hasNext()) {
                                String p = it.next();
                                JSONObject t = tg.optJSONObject(p);
                                Target x = new Target();
                                x.pkg = p;
                                if (t != null) {
                                    x.enabled = t.optBoolean("enabled", false);
                                    JSONObject fp = t.optJSONObject("frame_pacing");
                                    if (fp != null) {
                                        x.fpsOn = fp.optBoolean("enabled", false);
                                        x.fps = fp.optInt("target_fps", 60);
                                    }
                                    JSONObject rs = t.optJSONObject("resolution_scale");
                                    if (rs != null) {
                                        x.scaleOn = rs.optBoolean("enabled", false);
                                        x.scale = rs.optDouble("scale", 1.0);
                                    }
                                    JSONObject pf = t.optJSONObject("postfx");
                                    if (pf != null) {
                                        x.sharpOn = pf.optBoolean("enabled", false);
                                        x.sharpen = pf.optDouble("sharpen", 0.0);
                                    }
                                }
                                targets.add(x);
                            }
                        }
                    } catch (final Exception e) {
                        postFail("config parse error: " + e.getMessage());
                    }
                }

                final List<Target> fTargets = targets;
                final boolean fGlobal = global;
                final boolean fDaemon = daemon;
                ui.post(new Runnable() {
                    @Override
                    public void run() {
                        daemonUp = fDaemon;
                        globalSwitch.setOnCheckedChangeListener(null);
                        globalSwitch.setChecked(fGlobal);
                        globalSwitch.setOnCheckedChangeListener(new android.widget.CompoundButton.OnCheckedChangeListener() {
                            @Override
                            public void onCheckedChanged(android.widget.CompoundButton b, boolean on) {
                                setGlobal(on);
                            }
                        });
                        if (fDaemon) {
                            dot.setText("\u25CF");
                            dot.setTextColor(C_OK);
                            statusLine.setText("daemon running — "
                                    + fTargets.size() + " target(s)");
                            statusLine.setTextColor(C_TEXT);
                            startBtn.setVisibility(View.GONE);
                        } else {
                            dot.setText("\u25CF");
                            dot.setTextColor(C_BAD);
                            statusLine.setText("daemon not running");
                            statusLine.setTextColor(C_BAD);
                            startBtn.setVisibility(View.VISIBLE);
                        }
                        renderTargets(fTargets);
                    }
                });
            }
        });
    }

    private void renderOffline(String msg) {
        daemonUp = false;
        dot.setText("\u25CF");
        dot.setTextColor(C_BAD);
        statusLine.setText(msg);
        statusLine.setTextColor(C_BAD);
        startBtn.setVisibility(View.GONE);
        cards.removeAllViews();
        TextView t = txt(msg, 14, C_TEXT, false);
        t.setPadding(dp(4), dp(8), dp(4), dp(8));
        cards.addView(t, cardParams());
    }

    private void renderTargets(List<Target> list) {
        cards.removeAllViews();
        if (list.isEmpty()) {
            TextView t = txt("No targets yet — tap “Add app” to pick one.", 14, C_MUTED, false);
            t.setPadding(dp(4), dp(8), dp(4), dp(8));
            cards.addView(t, cardParams());
            return;
        }
        for (final Target t : list) {
            cards.addView(makeCard(t), cardParams());
        }
    }

    private View makeCard(final Target t) {
        LinearLayout c = card();
        c.setPadding(dp(14), dp(12), dp(14), dp(12));

        LinearLayout top = row();
        TextView pkg = txt(t.pkg, 15, C_TITLE, true);
        top.addView(pkg, lpW(0, 1));
        Switch en = new Switch(this);
        en.setText("on");
        en.setTextColor(C_TEXT);
        en.setChecked(t.enabled);
        en.setOnCheckedChangeListener(new android.widget.CompoundButton.OnCheckedChangeListener() {
            @Override
            public void onCheckedChanged(android.widget.CompoundButton b, boolean on) {
                act((on ? "ENABLE " : "DISABLE ") + t.pkg);
            }
        });
        top.addView(en, lpW(ViewGroup.LayoutParams.WRAP_CONTENT, 0));
        c.addView(top, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        c.addView(subRow("Frame pacing", t.enabled && t.fpsOn, t.fps, 30, 120,
                new ValueFmt() {
                    @Override
                    public String fmt(int v) {
                        return v + " fps";
                    }
                },
                new Apply() {
                    @Override
                    public void run(int v) {
                        act("FPS " + t.pkg + " " + v);
                    }
                },
                new Toggle() {
                    @Override
                    public void run(boolean on) {
                        act("FPS " + t.pkg + " " + (on ? "1" : "0"));
                    }
                }), lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        c.addView(subRow("Resolution scale", t.enabled && t.scaleOn,
                (int) Math.round(t.scale * 100.0), 25, 100,
                new ValueFmt() {
                    @Override
                    public String fmt(int v) {
                        return String.format(Locale.US, "%.2fx", v / 100.0);
                    }
                },
                new Apply() {
                    @Override
                    public void run(int v) {
                        act("SCALE " + t.pkg + " "
                                + String.format(Locale.US, "%.2f", v / 100.0));
                    }
                },
                new Toggle() {
                    @Override
                    public void run(boolean on) {
                        act("SCALE " + t.pkg + " " + (on ? "1" : "0"));
                    }
                }), lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        c.addView(subRow("Sharpen", t.enabled && t.sharpOn,
                (int) Math.round(t.sharpen * 100.0), 0, 100,
                new ValueFmt() {
                    @Override
                    public String fmt(int v) {
                        return String.format(Locale.US, "%.2f", v / 100.0);
                    }
                },
                new Apply() {
                    @Override
                    public void run(int v) {
                        act("SHARPEN " + t.pkg + " "
                                + String.format(Locale.US, "%.2f", v / 100.0));
                    }
                },
                new Toggle() {
                    @Override
                    public void run(boolean on) {
                        act("SHARPEN " + t.pkg + " " + (on ? "1" : "0"));
                    }
                }), lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout btns = row();
        Button inj = mkBtn("Re-inject");
        inj.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                act("INJECT " + t.pkg);
            }
        });
        btns.addView(inj, lpW(0, 1));
        Button rm = mkBtn("Remove");
        rm.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                confirmRemove(t.pkg);
            }
        });
        btns.addView(rm, lpW(0, 1));
        c.addView(btns, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        return c;
    }

    private interface ValueFmt {
        String fmt(int v);
    }

    private interface Apply {
        void run(int v);
    }

    private interface Toggle {
        void run(boolean on);
    }

    /**
     * One feature row: name + value, mini on/off switch, seek bar.
     * The sub-feature switch maps onto the FPS/SCALE/SHARPEN commands with
     * argument "1"/"0"; the daemon clamps values, so this is safe to send.
     */
    private View subRow(String name, boolean subOn, int value, int min, int max,
                        final ValueFmt fmt, final Apply apply, final Toggle toggle) {
        LinearLayout c = new LinearLayout(this);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setPadding(0, dp(8), 0, 0);

        LinearLayout top = row();
        TextView label = txt(name + " — " + fmt.fmt(value), 13, C_TEXT, false);
        top.addView(label, lpW(0, 1));
        Switch sw = new Switch(this);
        sw.setText("off");
        sw.setTextColor(C_MUTED);
        sw.setChecked(subOn);
        top.addView(sw, lpW(ViewGroup.LayoutParams.WRAP_CONTENT, 0));
        c.addView(top, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        SeekBar sb = new SeekBar(this);
        sb.setMin(min);
        sb.setMax(max);
        sb.setProgress(Math.max(min, Math.min(max, value)));
        sb.setEnabled(subOn);
        sb.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(SeekBar s, int v, boolean fromUser) {
                if (fromUser) label.setText(name + " — " + fmt.fmt(v));
            }

            @Override
            public void onStartTrackingTouch(SeekBar s) {
            }

            @Override
            public void onStopTrackingTouch(SeekBar s) {
                apply.run(s.getProgress());
            }
        });
        sw.setOnCheckedChangeListener(new android.widget.CompoundButton.OnCheckedChangeListener() {
            @Override
            public void onCheckedChanged(android.widget.CompoundButton b, boolean on) {
                toggle.run(on);
            }
        });
        c.addView(sb, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        return c;
    }

    private void confirmRemove(final String pkg) {
        new AlertDialog.Builder(this)
                .setTitle("Remove " + pkg + "?")
                .setMessage("Deletes the target and removes the injected shim "
                        + "from the app (takes effect after the app restarts).")
                .setPositiveButton("Remove", new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface d, int w) {
                        act("RESET " + pkg);
                    }
                })
                .setNegativeButton("Cancel", null)
                .show();
    }

    // ---------------------------------------------------------------- dialogs

    private void showAddApp() {
        pool.execute(new Runnable() {
            @Override
            public void run() {
                if (!ensureSu()) return;
                final List<String> pkgs = new ArrayList<String>();
                try {
                    JSONObject o = new JSONObject(ctl("PKGS"));
                    JSONArray a = o.getJSONArray("packages");
                    for (int i = 0; i < a.length(); i++) pkgs.add(a.getString(i));
                    Collections.sort(pkgs);
                } catch (final Exception e) {
                    postFail("cannot list packages: " + e.getMessage());
                    return;
                }
                ui.post(new Runnable() {
                    @Override
                    public void run() {
                        addAppDialog(pkgs);
                    }
                });
            }
        });
    }

    private void addAppDialog(final List<String> all) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        final EditText filter = new EditText(this);
        filter.setHint("filter…");
        filter.setSingleLine();
        box.addView(filter, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        final ListView lv = new ListView(this);
        box.addView(lv, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(380)));

        final ArrayAdapter<String> adapter = new ArrayAdapter<String>(this,
                android.R.layout.simple_list_item_1, new ArrayList<String>(all));
        lv.setAdapter(adapter);
        filter.addTextChangedListener(new TextWatcher() {
            @Override
            public void afterTextChanged(Editable s) {
                List<String> f = new ArrayList<String>();
                String q = s.toString().toLowerCase(Locale.US);
                for (String p : all) {
                    if (p.contains(q)) f.add(p);
                }
                ArrayAdapter<String> a2 = new ArrayAdapter<String>(MainActivity.this,
                        android.R.layout.simple_list_item_1, f);
                lv.setAdapter(a2);
            }

            @Override
            public void beforeTextChanged(CharSequence s, int a, int b, int c) {
            }

            @Override
            public void onTextChanged(CharSequence s, int a, int b, int c) {
            }
        });
        lv.setOnItemClickListener(new AdapterView.OnItemClickListener() {
            @Override
            public void onItemClick(AdapterView<?> parent, View view,
                                    final int position, long id) {
                final ArrayAdapter<String> cur = (ArrayAdapter<String>) lv.getAdapter();
                final String pkg = cur.getItem(position);
                new AlertDialog.Builder(MainActivity.this)
                        .setTitle(pkg)
                        .setMessage("Enable JXP for this app?\n"
                                + "The shim is injected now; the app must be "
                                + "restarted to pick it up.")
                        .setPositiveButton("Enable", new DialogInterface.OnClickListener() {
                            @Override
                            public void onClick(DialogInterface d, int w) {
                                d.dismiss();
                                dlg.dismiss();
                                act("ENABLE " + pkg);
                            }
                        })
                        .setNegativeButton("Cancel", null)
                        .show();
            }
        });
        dlg = new AlertDialog.Builder(this)
                .setTitle("Installed apps")
                .setView(box)
                .setNegativeButton("Close", null)
                .show();
    }

    private AlertDialog dlg;

    private void showLog() {
        pool.execute(new Runnable() {
            @Override
            public void run() {
                if (!ensureSu()) return;
                final Su.Res r = su.run("tail -n 300 " + LOGFILE);
                ui.post(new Runnable() {
                    @Override
                    public void run() {
                        logDialog(r.out.toString().trim());
                    }
                });
            }
        });
    }

    private void logDialog(final String text) {
        ScrollView sc = new ScrollView(this);
        TextView tv = new TextView(this);
        tv.setText(text.isEmpty() ? "(log is empty)" : text);
        tv.setTextSize(11);
        tv.setTypeface(Typeface.MONOSPACE);
        tv.setTextColor(0xFFD1FAE5);
        tv.setBackgroundColor(0xFF0B1220);
        tv.setPadding(dp(12), dp(12), dp(12), dp(12));
        sc.addView(tv, lpM(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        new AlertDialog.Builder(this)
                .setTitle("daemon.log (last 300 lines)")
                .setView(sc)
                .setNeutralButton("Refresh", new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface d, int w) {
                        d.dismiss();
                        showLog();
                    }
                })
                .setNegativeButton("Close", null)
                .show();
    }
}
