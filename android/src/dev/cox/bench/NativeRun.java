package dev.cox.bench;

import android.os.SystemClock;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.time.Instant;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicReference;
import org.json.*;

/** One warm-up and N measured rounds. Every invocation is a new process. */
final class NativeRun {
    static final String COX="Cox AOT", RUST="Rust AOT", VM="Cox VM", CHECK="Compiler";

    static final class Workload {
        final String id, name, engine, fixture, executable;
        final String[] args;

        Workload(String id, String engine, String label, String fixture, String binary, String... args) {
            this.id=id;
            this.engine=engine;
            this.name=engine+" · "+label;
            this.fixture=fixture;
            this.executable="lib"+binary+".so";
            this.args=args;
        }
    }

    // The order here is also the stable order used by the report schema.
    static final Workload[] TESTS = {
        new Workload("aotLoop", COX, "integer loop", "loop", "loop"),
        new Workload("rustLoop", RUST, "integer loop", "loop", "rust", "loop"),
        new Workload("vmLoop", VM, "integer loop", "loop", "cox", "run", "loop.cox"),
        new Workload("aotArray", COX, "array", "array", "array"),
        new Workload("rustArray", RUST, "array", "array", "rust", "array"),
        new Workload("vmArray", VM, "array", "array", "cox", "run", "array.cox"),
        new Workload("edit", COX, "5 tracks", "edit", "setlist", "1200", "15"),
        new Workload("plan", COX, "100 tracks", "plan", "setlist", "21600", "15"),
        new Workload("shift", COX, "timestamp shift", "shift", "shift", "-250"),
        new Workload("check", CHECK, "type check", "check", "cox", "check", "setlist.cox")
    };
    static final int COUNT = TESTS.length;
    private final MainActivity host;
    final int rounds;
    private File dir;
    private final ScheduledExecutorService watchdog = Executors.newSingleThreadScheduledExecutor();
    private volatile boolean stopped;
    private volatile Process current;
    interface Listener { void step(int round, int i, int index); }

    NativeRun(MainActivity host, int rounds) {
        this.host = host;
        this.rounds = rounds;
    }
    void cancel() {
        stopped = true;
        Process p = current;
        if (p != null) p.destroyForcibly();
    }
    private void ensureActive() throws InterruptedException {
        if (stopped) throw new InterruptedException("Cancelled");
    }
    private void stage(String path) throws IOException {
        String asset = "fixtures" + path;
        File dest = new File(dir.getPath() + path);
        String[] children = host.getAssets().list(asset);
        if (children != null && children.length > 0) {
            if (!dest.isDirectory() && !dest.mkdir()) throw new IOException("Could not create test folder");
            for (String child : children) stage(path + "/" + child);
        } else {
            try (InputStream in = host.getAssets().open(asset)) {
                Files.copy(in, dest.toPath());
            }
        }
    }
    private static void clean(File dir) {
        File[] files = dir.listFiles();
        if (files != null) for (File f : files) clean(f);
        dir.delete();
    }

    private JSONObject execute(Workload test) throws Exception {
        List<String> cmd = new ArrayList<>();
        cmd.add(new File(host.getApplicationInfo().nativeLibraryDir,test.executable).getAbsolutePath());
        Collections.addAll(cmd,test.args);
        File out = new File(dir,"stdout"), err = new File(dir,"stderr");
        ProcessBuilder pb = new ProcessBuilder(cmd).directory(dir)
                .redirectInput(new File(dir,test.fixture+".in")).redirectOutput(out).redirectError(err);
        ensureActive();
        // Keep timer setup outside the measured interval. A late timeout can
        // only stop its own child. Blocking waitFor avoids polling delays.
        AtomicReference<Process> guarded = new AtomicReference<>();
        ScheduledFuture<?> timeout = watchdog.schedule(()->{
            Process child=guarded.get();
            if (child!=null) child.destroyForcibly();
        },30,TimeUnit.SECONDS);
        int code;
        long elapsed;
        try {
            long start = SystemClock.elapsedRealtimeNanos();
            Process p = pb.start();
            current = p;
            guarded.set(p);
            if (stopped || timeout.isDone() || SystemClock.elapsedRealtimeNanos()-start>=30000000000L)
                p.destroyForcibly();
            code = p.waitFor();
            elapsed = SystemClock.elapsedRealtimeNanos() - start;
        } finally {
            guarded.set(null);
            current = null;
            timeout.cancel(false);
        }
        ensureActive();
        String key=test.id;
        if (elapsed >= 30000000000L) throw new IOException(key+" timed out after 30 seconds");
        JSONObject sample = new JSONObject().put("ms",elapsed/1e6).put("batch",1);
        for (String line : Files.readAllLines(err.toPath(), StandardCharsets.UTF_8)) {
            if (line.matches("COX_RSS_KIB=[0-9]+") && !sample.has("rssKiB"))
                sample.put("rssKiB",Long.parseLong(line.split("=")[1]));
            else if (line.matches("COX_NS=[0-9]+") && !sample.has("ns"))
                sample.put("ns",Long.parseLong(line.split("=")[1]));
            else if (!line.isEmpty()) throw new IOException(key+" failed: "+line.substring(0,Math.min(160,line.length())));
        }
        if (code != 0) throw new IOException(key+" exited with status "+code);
        if (!Arrays.equals(Files.readAllBytes(out.toPath()),Files.readAllBytes(new File(dir,test.fixture+".out").toPath())))
            throw new IOException(key+" returned an unexpected answer");
        if (sample.optLong("ns",-1)<=0 || sample.getLong("ns")>elapsed)
            throw new IOException(key+" reported an invalid in-process timing");
        return sample;
    }

    private void observe(JSONArray conditions,int round) throws Exception {
        JSONObject snapshot = new JSONObject(host.bridge.sample()).put("round",round);
        conditions.put(snapshot);
        if (snapshot.optInt("thermal") >= 3)
            throw new IOException("Android reported high heat. Let your phone cool down and try again.");
    }

    /** Summarize clocks independently. The warm-up is stored outside samples. */
    private int summarize(JSONObject test) throws JSONException {
        JSONArray samples=test.getJSONArray("samples");
        double[] times=new double[rounds], inner=new double[rounds];
        int peak=0;
        for(int r=0;r<rounds;r++) {
            JSONObject sample=samples.getJSONObject(r);
            times[r]=sample.getDouble("ms");
            inner[r]=sample.getLong("ns")/1e6;
            peak=Math.max(peak,sample.optInt("rssKiB"));
        }
        Arrays.sort(times);
        Arrays.sort(inner);
        test.put("stats",new JSONObject().put("medianMs",times[rounds/2])
                .put("minMs",times[0]).put("maxMs",times[rounds-1])
                .put("medianInnerMs",inner[rounds/2]).put("minInnerMs",inner[0])
                .put("maxInnerMs",inner[rounds-1]).put("maxRssKiB",peak));
        return peak;
    }

    JSONObject measure(Listener listener) throws Exception {
        try {
            dir = Files.createTempDirectory(host.getCacheDir().toPath(),"run-").toFile();
            stage("");
            JSONArray tests = new JSONArray(), conditions = new JSONArray(), order = new JSONArray();
            JSONObject report = new JSONObject().put("suite","CB2-N").put("version","2.0")
                    .put("runtime","Cox 0.3.0").put("rustVersion","rustc 1.101.0")
                    .put("device",new JSONObject(host.bridge.deviceInfo())).put("rounds",rounds)
                    .put("mode",rounds==3?"Quick":rounds==7?"Standard":"Extended").put("rust",true)
                    .put("tests",tests).put("conditions",conditions).put("order",order)
                    .put("started",Instant.now().toString());
            for(Workload w:TESTS) tests.put(new JSONObject().put("id",w.id)
                    .put("name",w.name).put("engine",w.engine).put("samples",new JSONArray()));
            observe(conditions,-1);
            for(int r=0;r<=rounds;r++) {
                JSONArray sequence = new JSONArray();
                order.put(sequence);
                for(int i=0;i<COUNT;i++) {
                    ensureActive();
                    // Rotate the lead test and reverse direction on alternate rounds.
                    int idx=(COUNT+r+((r&1)==0?i:-i))%COUNT;
                    sequence.put(TESTS[idx].id);
                    listener.step(r,i,idx);
                    JSONObject sample=execute(TESTS[idx]);
                    JSONObject test=tests.getJSONObject(idx);
                    if(r==0) test.put("warmup",sample);
                    else test.getJSONArray("samples").put(sample);
                }
                observe(conditions,r);
            }
            int hostMax=0;
            for(int i=0;i<conditions.length();i++)
                hostMax=Math.max(hostMax,conditions.getJSONObject(i).optInt("hostPssKiB"));
            int cox=0, rust=0, vm=0;
            for(int i=0;i<COUNT;i++) {
                int peak=summarize(tests.getJSONObject(i));
                String engine=TESTS[i].engine;
                if (COX.equals(engine)) cox=Math.max(cox,peak);
                if (RUST.equals(engine)) rust=Math.max(rust,peak);
                if (VM.equals(engine)) vm=Math.max(vm,peak);
            }
            return report.put("passed",true).put("hostPssMaxKiB",hostMax).put("coxRssMaxKiB",cox)
                    .put("vmRssMaxKiB",vm).put("rustRssMaxKiB",rust).put("finished",Instant.now().toString());
        } finally {
            watchdog.shutdownNow();
            if (dir!=null) clean(dir);
        }
    }
}
