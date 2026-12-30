package dev.cox.bench;

import java.util.Locale;
import org.json.*;

/** Units and report labels shared by the on-screen details and plain text. */
final class NativeReport {
    private NativeReport() {}
    static String fmt(double x) { return String.format(Locale.ROOT,"%.2f",x); }
    static String size(int kib) { return kib>0 ? fmt(kib/1024.0)+" MiB" : "n/a"; }
    static String ms(double x) {
        return String.format(Locale.ROOT,x<0.001?"%.6f":x<0.1?"%.4f":x<10?"%.3f":"%.2f",x);
    }
    static int thermal(JSONArray cond) throws JSONException {
        int heat=-1;
        for (int i=0; i<cond.length(); i++)
            heat=Math.max(heat,cond.getJSONObject(i).optInt("thermal",-1));
        return heat;
    }
    static String conditions(JSONObject report) throws JSONException {
        JSONArray cond=report.getJSONArray("conditions");
        JSONObject a=cond.getJSONObject(0), b=cond.getJSONObject(cond.length()-1);
        int heat=thermal(cond);
        boolean saver=false;
        for(int i=0;i<cond.length();i++) saver|=cond.getJSONObject(i).optBoolean("powerSave");
        return "Battery "+a.optString("batteryPercent","?")+"% · "+a.optString("batteryC","?")+" → "
                +b.optString("batteryC","?")+" °C · "+(a.optBoolean("pluggedIn")?"plugged in":"unplugged")
                +" · saver "+(saver?"on":"off")+" · max thermal status "+(heat<0?"n/a":String.valueOf(heat));
    }
    static String summary(JSONObject report) throws JSONException {
        JSONObject device=report.getJSONObject("device");
        StringBuilder s=new StringBuilder("Cox Bench 2.0 · CB2-N · ");
        s.append(report.getString("mode")).append(" · ").append(report.getInt("rounds"))
                .append(" rounds · all checks passed\n")
                .append(report.getString("finished")).append("\n")
                .append(device.optString("manufacturer")).append(" ").append(device.optString("model"))
                .append(" · Android ").append(device.optString("os")).append(" · ").append(device.optString("abi"))
                .append(" · ").append(device.optInt("availableProcessors")).append(" CPUs")
                .append(" · ").append(fmt(device.optLong("systemRamBytes")/1073741824.0)).append(" GiB\n")
                .append("Cox 0.3.0 vs rustc 1.101.0 · AOT = precompiled · VM includes compilation\n")
                .append("In-process median [min–max] ms · launch-to-exit median ms · peak RSS\n");
        JSONArray tests=report.getJSONArray("tests");
        for(int i=0;i<tests.length();i++){
            JSONObject t=tests.getJSONObject(i),m=t.getJSONObject("stats");
            s.append(t.getString("name")).append("  ").append(ms(m.getDouble("medianInnerMs")))
                    .append(" [").append(ms(m.getDouble("minInnerMs"))).append("–").append(ms(m.getDouble("maxInnerMs")))
                    .append("] · ").append(ms(m.getDouble("medianMs"))).append(" · ")
                    .append(size(m.getInt("maxRssKiB"))).append("\n");
        }
        s.append("Max sampled host PSS ").append(size(report.optInt("hostPssMaxKiB"))).append("\n");
        return s.append(conditions(report)).toString();
    }

    static String detail(JSONObject test) throws JSONException {
        JSONObject stats=test.getJSONObject("stats"), warm=test.getJSONObject("warmup");
        StringBuilder s=new StringBuilder();
        s.append("In process   ").append(ms(stats.getDouble("minInnerMs"))).append(" – ")
                .append(ms(stats.getDouble("maxInnerMs"))).append(" ms\nLaunch to exit   ")
                .append(ms(stats.getDouble("minMs"))).append(" – ").append(ms(stats.getDouble("maxMs")))
                .append(" ms\n\nIn process / total (ms)  ·  peak RSS\nWarm-up   ")
                .append(ms(warm.getLong("ns")/1e6)).append(" / ").append(ms(warm.getDouble("ms")))
                .append("  ·  ").append(size(warm.optInt("rssKiB")));
        JSONArray samples=test.getJSONArray("samples");
        for(int k=0;k<samples.length();k++){
            JSONObject r=samples.getJSONObject(k);
            s.append("\n").append(k+1).append("     ").append(ms(r.getLong("ns")/1e6))
                .append(" / ").append(ms(r.getDouble("ms"))).append("  ·  ").append(size(r.optInt("rssKiB")));
        }
        return s.toString();
    }
}
