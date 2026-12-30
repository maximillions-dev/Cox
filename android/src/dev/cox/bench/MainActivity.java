package dev.cox.bench;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.*;
import android.net.Uri;
import android.os.*;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import org.json.JSONObject;
import org.json.JSONException;

/** Native Android host for the packaged benchmark executables. */
public final class MainActivity extends Activity {
    private static final int SAVE = 10;
    private static final String PENDING = "pendingJson";
    private String pending;
    private String device = "{}";

    private NativePanel panel;
    final BenchBridge bridge = new BenchBridge();

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (state != null) pending = state.getString(PENDING);
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(0xff101112);
        if (Build.VERSION.SDK_INT >= 30) {
            getWindow().setDecorFitsSystemWindows(false);
            root.setOnApplyWindowInsetsListener((view, insets) -> {
                android.graphics.Insets p = insets.getInsets(WindowInsets.Type.systemBars()
                        | WindowInsets.Type.ime() | WindowInsets.Type.displayCutout());
                view.setPadding(p.left, p.top, p.right, p.bottom);
                return WindowInsets.CONSUMED;
            });
        }
        setContentView(root);
        device = deviceDescription();
        panel = new NativePanel(this);
        root.addView(panel, new FrameLayout.LayoutParams(-1, -1));
    }

    private String deviceDescription() {
        JSONObject info = new JSONObject();
        try {
            info.put("manufacturer",Build.MANUFACTURER);
            info.put("model",Build.MODEL);
            info.put("os",Build.VERSION.RELEASE);
            info.put("api",Build.VERSION.SDK_INT);
            info.put("abi",Build.SUPPORTED_ABIS[0]);
            info.put("app64Bit",android.os.Process.is64Bit());
            info.put("availableProcessors",Runtime.getRuntime().availableProcessors());
            ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
            getSystemService(ActivityManager.class).getMemoryInfo(mi);
            info.put("systemRamBytes",mi.totalMem);
        } catch (JSONException | RuntimeException ignored) { }
        return info.toString();
    }

    private void toast(String text) { Toast.makeText(this,text,Toast.LENGTH_SHORT).show(); }

    final class BenchBridge {
        String deviceInfo() { return device; }

        // Called between rounds, never inside a workload's timed interval.
        String sample() {
            JSONObject info = new JSONObject();
            try {
                long pss = Debug.getPss();
                if (pss>0) info.put("hostPssKiB",pss);
                PowerManager power = getSystemService(PowerManager.class);
                info.put("powerSave", power.isPowerSaveMode());
                if (Build.VERSION.SDK_INT >= 29) info.put("thermal",power.getCurrentThermalStatus());
                Intent b = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
                if (b != null) {
                    int level=b.getIntExtra(BatteryManager.EXTRA_LEVEL,-1);
                    int scale=b.getIntExtra(BatteryManager.EXTRA_SCALE,0);
                    if (level>=0 && scale>0) info.put("batteryPercent",Math.round(100f*level/scale));
                    if (b.hasExtra(BatteryManager.EXTRA_TEMPERATURE)) {
                        info.put("batteryC",b.getIntExtra(BatteryManager.EXTRA_TEMPERATURE,0)/10.0);
                    }
                    info.put("pluggedIn",b.getIntExtra(BatteryManager.EXTRA_PLUGGED,0)!=0);
                }
            } catch (JSONException | RuntimeException ignored) { }
            return info.toString();
        }

        void copy(String report) {
            if(report==null || report.length()>30000) return;
            runOnUiThread(()->{
                try {
                    getSystemService(ClipboardManager.class).setPrimaryClip(
                            ClipData.newPlainText("Cox Bench report",report));
                    if(Build.VERSION.SDK_INT<33) toast("Report copied");
                } catch(RuntimeException e) { toast("Copy failed. Try Share instead."); }
            });
        }

        void share(String report) {
            if(report==null || report.length()>30000) return;
            runOnUiThread(()->{
                Intent send = new Intent(Intent.ACTION_SEND).setType("text/plain");
                send.putExtra(Intent.EXTRA_SUBJECT,"Cox Bench report");
                send.putExtra(Intent.EXTRA_TEXT,report);
                try { startActivity(Intent.createChooser(send,"Share benchmark")); }
                catch (ActivityNotFoundException e) { toast("No sharing app available. Try Copy."); }
            });
        }

        void save(String data) {
            if(data==null || data.length()>180000) return;
            runOnUiThread(()->{
                if (pending!=null) return;
                pending=data;
                Intent choose = new Intent(Intent.ACTION_CREATE_DOCUMENT)
                        .addCategory(Intent.CATEGORY_OPENABLE).setType("application/json")
                        .putExtra(Intent.EXTRA_TITLE,"Cox-Bench-2-"+System.currentTimeMillis()+".json");
                try { startActivityForResult(choose,SAVE); }
                catch (ActivityNotFoundException e) { pending=null; toast("No document picker. Try Copy."); }
            });
        }
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        if (pending!=null) state.putString(PENDING,pending);
        super.onSaveInstanceState(state);
    }

    @Override protected void onActivityResult(int request,int status,Intent data) {
        super.onActivityResult(request,status,data);
        if(request!=SAVE) return;
        String report=pending;
        pending=null;
        if(status!=RESULT_OK || data==null || data.getData()==null) return;
        if(report==null) { toast("Save again from your results"); return; }
        Uri dest=data.getData();
        new Thread(()->{
            try (OutputStream stream=getContentResolver().openOutputStream(dest,"w")) {
                if(stream==null) throw new IOException();
                stream.write(report.getBytes(StandardCharsets.UTF_8));
                stream.flush();
            } catch(IOException | RuntimeException e) {
                runOnUiThread(()->toast("Could not save JSON. Try another folder."));
                return;
            }
            runOnUiThread(()->toast("JSON saved"));
        }).start();
    }

    @Override public void onBackPressed() {
        if (!panel.back()) super.onBackPressed();
    }
    @Override protected void onPause() {
        if (panel!=null) panel.interrupt();
        super.onPause();
    }
}
