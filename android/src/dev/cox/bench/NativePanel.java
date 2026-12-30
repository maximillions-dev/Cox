package dev.cox.bench;

import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.*;
import android.os.Build;
import android.view.*;
import android.widget.*;
import static dev.cox.bench.NativeReport.*;
import org.json.*;

final class NativePanel extends ScrollView {
    private static final int LIME=0xffc3fa68, INK=0xff101112, WHITE=0xfff4f5ee,
            PANEL=0xff1e2022, SOFT=0xffafb3b8, VIOLET=0xffc6b3ff, MINT=0xff74dbdc, LINE=0xff333638;
    private final MainActivity app;
    private final LinearLayout page;
    private final SharedPreferences store;
    private NativeRun active;
    private int rounds=7;
    private boolean showingResults;
    private final TextView[] modes=new TextView[3];
    private TextView caption;
    private final int[] lengths={3,7,15};
    private String diagnostic;

    NativePanel(MainActivity owner) {
        super(owner);
        app=owner;
        store=app.getSharedPreferences("native-v2",0);
        setFillViewport(true);
        setOverScrollMode(OVER_SCROLL_NEVER);
        page=new LinearLayout(app);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setGravity(Gravity.CENTER_HORIZONTAL);
        addView(page,new ScrollView.LayoutParams(-1,-2));
        home(null);
    }
    @Override protected void onMeasure(int widthSpec,int heightSpec) {
        int w=View.MeasureSpec.getSize(widthSpec);
        int pad=Math.max(dp(20),(w-dp(500))/2);
        if(page.getPaddingLeft()!=pad) page.setPadding(pad,dp(16),pad,dp(32));
        super.onMeasure(widthSpec,heightSpec);
    }

    private int dp(double n) { return Math.round((float)n*getResources().getDisplayMetrics().density); }
    private GradientDrawable shape(int color,int radius) {
        GradientDrawable g=new GradientDrawable();
        g.setColor(color); g.setCornerRadius(dp(radius));
        return g;
    }
    private LinearLayout box(boolean row) {
        LinearLayout b=new LinearLayout(app);
        b.setOrientation(row?LinearLayout.HORIZONTAL:LinearLayout.VERTICAL);
        b.setGravity(row?Gravity.CENTER_VERTICAL:Gravity.CENTER_HORIZONTAL);
        return b;
    }
    private TextView text(String s,int size,int color,boolean bold) {
        TextView t=new TextView(app);
        t.setText(s); t.setTextSize(size); t.setTextColor(color);
        t.setTypeface(Typeface.create(bold?"sans-serif-medium":"sans-serif",Typeface.NORMAL));
        t.setIncludeFontPadding(false);
        t.setGravity(Gravity.CENTER_VERTICAL);
        return t;
    }
    private void add(View v,int gap) {
        LinearLayout.LayoutParams p=new LinearLayout.LayoutParams(-1,-2);
        p.topMargin=dp(gap);
        page.addView(v,p);
    }
    private void center(String s,int size,int color,int gap) {
        TextView t=text(s,size,color,false);
        t.setGravity(Gravity.CENTER);
        add(t,gap);
    }
    private void fill(LinearLayout row,View v) {
        row.addView(v,new LinearLayout.LayoutParams(0,-2,1));
    }
    private TextView button(String s,boolean primary,OnClickListener click) {
        TextView t=text(s,primary?17:15,primary?INK:WHITE,true);
        t.setMinHeight(dp(primary?56:50)); t.setGravity(Gravity.CENTER);
        t.setPadding(dp(8),dp(8),dp(8),dp(8));
        t.setBackground(new RippleDrawable(ColorStateList.valueOf(primary?0x35000000:0x30ffffff),
                shape(primary?LIME:PANEL,18), null));
        t.setFocusable(true); t.setOnClickListener(click);
        return t;
    }
    private void header(boolean home) {
        showingResults=!home;
        page.removeAllViews();
        LinearLayout row=box(true);
        ImageView icon=new ImageView(app);
        icon.setBackground(shape(LIME,13));
        icon.setImageResource(R.drawable.rooster);
        icon.setScaleType(ImageView.ScaleType.CENTER_CROP);
        row.addView(icon,dp(42),dp(42));
        TextView brand=text("Cox Bench",23,WHITE,true);
        brand.setPadding(dp(12),0,0,0);
        fill(row,brand);
        if(home && store.contains("last")) {
            TextView last=button("Last run",false,v->{
                try { results(new JSONObject(store.getString("last",""))); }
                catch(JSONException e) { store.edit().clear().apply(); home("Saved result unreadable."); }
            });
            row.addView(last);
        } else if(home) {
            row.addView(text("v2.0",14,SOFT,false));
        } else if(active==null) row.addView(button("Done",false,v->home(null)));
        add(row,0);
        post(()->scrollTo(0,0));
    }

    /** Segmented speedometer. During a run each tick tracks actual progress. */
    final class Dial extends View {
        final Paint pen=new Paint(Paint.ANTI_ALIAS_FLAG);
        int done=-1;
        Dial(){ super(app); }
        @Override protected void onDraw(Canvas c) {
            float r=Math.min(getWidth()/2f-dp(6),getHeight()-dp(10));
            float x=getWidth()/2f, y=getHeight()-dp(4);
            pen.setStrokeCap(Paint.Cap.ROUND);
            for(int i=0;i<=64;i++){
                double angle=Math.PI*(1+i/64.0);
                float a=(float)Math.cos(angle), b=(float)Math.sin(angle);
                int finished=done<0?46:Math.round(64f*done/((rounds+1)*NativeRun.COUNT));
                boolean main=i%8==0;
                pen.setStrokeWidth(dp(main?3.4:2.25));
                pen.setColor(i<=finished?(i<finished-4?LIME:WHITE):0xff3a3d3f);
                float d=r-dp(main?21:13);
                c.drawLine(x+a*d,y+b*d,x+a*r,y+b*r,pen);
            }
        }
    }
    private Dial dial;
    private TextView headline, meterSub;
    private void meter(String big,String small) {
        FrameLayout hero=new FrameLayout(app);
        dial=new Dial();
        hero.addView(dial,new FrameLayout.LayoutParams(-1,dp(158),Gravity.CENTER));
        LinearLayout overlay=box(false);
        TextView version=text("COX  0.3.0",12,LIME,true);
        version.setLetterSpacing(.13f);
        overlay.addView(version);
        headline=text(big,34,WHITE,true);
        headline.setPadding(0,dp(4),0,dp(3));
        overlay.addView(headline);
        meterSub=text(small,14,SOFT,false);
        overlay.addView(meterSub);
        hero.addView(overlay,new FrameLayout.LayoutParams(-2,-2,Gravity.BOTTOM|Gravity.CENTER_HORIZONTAL));
        add(hero,22);
    }

    private void select(int n) {
        rounds=n;
        for(int i=0;i<modes.length;i++) {
            boolean on=lengths[i]==n;
            modes[i].setBackground(shape(on?0xff383c3f:PANEL,14));
            modes[i].setTextColor(on?LIME:SOFT);
            modes[i].setSelected(on);
        }
        caption.setText("1 warm-up  +  "+rounds+" measured rounds");
    }

    private void home(String note) {
        header(true);
        if(note!=null) {
            add(text(note,15,0xffffbe98,true),16);
            if(diagnostic!=null) add(button("Copy diagnostic",false,v->app.bridge.copy(diagnostic)),8);
        }
        meter("Ready","Cox vs Rust");
        center(Build.MODEL+"   ·   Android "+Build.VERSION.RELEASE+"   ·   "+Build.SUPPORTED_ABIS[0],13,SOFT,19);
        LinearLayout picker=box(true);
        picker.setPadding(dp(4),dp(4),dp(4),dp(4));
        picker.setBackground(shape(PANEL,18));
        String[] names={"Quick","Standard","Extended"};
        for(int i=0;i<3;i++) {
            int n=lengths[i];
            modes[i]=button(names[i],false,v->select(n));
            modes[i].setPadding(dp(2),dp(4),dp(2),dp(4));
            modes[i].setMinHeight(dp(46));
            fill(picker,modes[i]);
        }
        add(picker,22);
        caption=text("",14,SOFT,false);
        caption.setGravity(Gravity.CENTER);
        add(caption,11);
        select(rounds);
        add(button("Start benchmark",true,v->start()),18);
        center("Keep the app open and your phone cool.",13,SOFT,11);
        LinearLayout row=box(true);
        fill(row,text("Native workloads",18,WHITE,true));
        row.addView(text("10 tests",14,SOFT,false));
        add(row,27);
        group(LIME,"Cox 0.3.0  ·  Native","Loop, array, two setlists and a timestamp shift");
        group(VIOLET,"Rust 1.101.0  ·  Native","Same loop and array, compiled ahead of time");
        group(MINT,"Cox 0.3.0  ·  VM","Compile and run both tasks, plus a compiler check");
        center("Offline   ·   No permissions   ·   CB2-N",12,SOFT,23);
    }
    private void group(int color,String label,String sub) {
        LinearLayout row=box(true);
        View stripe=new View(app);
        stripe.setBackground(shape(color,3));
        row.addView(stripe,dp(4),dp(34));
        LinearLayout labels=box(false);
        labels.setPadding(dp(13),0,0,0);
        labels.addView(text(label,16,color,true),-1,-2);
        TextView t=text(sub,14,SOFT,false);
        t.setPadding(0,dp(4),0,0);
        labels.addView(t,-1,-2);
        fill(row,labels);
        add(row,16);
    }

    private void start() {
        if(active!=null) return;
        diagnostic=null;
        NativeRun run = new NativeRun(app,rounds);
        active=run;
        setKeepScreenOn(true);
        header(false);
        meter("0%","Preparing");
        dial.done=0;
        TextView label=text("Preparing inputs",21,WHITE,true);
        label.setGravity(Gravity.CENTER);
        add(label,32);
        center("Keep Cox Bench in the foreground.",15,SOFT,12);
        add(button("Stop run",false,v->interrupt()),30);
        new Thread(()->{
            try {
                JSONObject result=run.measure((r,i,index)->app.runOnUiThread(()->{
                    if (active!=run) return;
                    dial.done=r*NativeRun.COUNT+i;
                    dial.invalidate();
                    headline.setText((100*dial.done/((rounds+1)*NativeRun.COUNT))+"%");
                    meterSub.setText(r==0?"Warm-up":"Round "+r+" of "+rounds);
                    label.setText(NativeRun.TESTS[index].name);
                    label.setTextColor(colorFor(index));
                }));
                app.runOnUiThread(()->{
                    if(active!=run) return;
                    setKeepScreenOn(false);
                    active=null;
                    store.edit().putString("last",result.toString()).apply();
                    try { results(result); }
                    catch(JSONException e) { fail(e); }
                });
            } catch(Exception e) {
                app.runOnUiThread(()->{if(active==run) fail(e);});
            }
        },"Cox-native").start();
    }
    private void fail(Exception e) {
        active=null;
        setKeepScreenOn(false);
        diagnostic="Cox Bench 2.0 · CB2-N\n"+app.bridge.deviceInfo()+"\n"+e+"\n"+app.bridge.sample();
        home("Run stopped. "+e.getMessage());
    }
    void interrupt(){
        if(active==null) return;
        active.cancel();
        active=null;
        setKeepScreenOn(false);
        home("Run stopped. Partial results discarded.");
    }
    boolean back(){
        if(active!=null) {interrupt(); return true;}
        if(showingResults){home(null); return true;}
        return false;
    }

    private static int colorFor(int index) {
        String engine=NativeRun.TESTS[index].engine;
        if (NativeRun.COX.equals(engine)) return LIME;
        if (NativeRun.RUST.equals(engine)) return VIOLET;
        return MINT;
    }

    /** A linear bar shows the measured value relative to its matched AOT pair. */
    private final class Bar extends View {
        final Paint pen=new Paint(Paint.ANTI_ALIAS_FLAG);
        final int color;
        final float fraction;
        Bar(int color,double fraction) {
            super(app);
            this.color=color;
            this.fraction=(float)fraction;
        }
        @Override protected void onDraw(Canvas c) {
            float w=getWidth(),h=getHeight();
            pen.setColor(LINE);
            c.drawRoundRect(0,0,w,h,h/2,h/2,pen);
            if (fraction>0) {
                pen.setColor(color);
                c.drawRoundRect(0,0,w*fraction,h,h/2,h/2,pen);
            }
        }
    }

    private final TextView[] metrics=new TextView[3];
    private static final String[] KEYS={"medianInnerMs","medianMs","maxRssKiB"};
    private static final String[] LABELS={"In process","Total time","Peak RAM"};
    private static final String[] HELP={
        "Median inside each process, excluding launch. Lower is faster.",
        "Median from process launch to exit, including I/O. Lower is faster.",
        "Highest process RSS across measured runs. Includes resident shared pages."
    };
    private TextView metricHelp;
    private LinearLayout charts;
    private void selectMetric(JSONArray tests,int metric) throws JSONException {
        for (int i=0;i<metrics.length;i++) {
            boolean on=metric==i;
            metrics[i].setSelected(on);
            metrics[i].setBackground(shape(on?0xff383c3f:PANEL,14));
            metrics[i].setTextColor(on?LIME:SOFT);
        }
        metricHelp.setText(HELP[metric]);
        charts.removeAllViews();
        chart(tests,metric,0,"Integer loop","2 million iterations");
        chart(tests,metric,3,"Array access","200,000 integers");
    }
    private static String metricText(double v,int metric) {
        return metric==2 ? size((int)v) : ms(v)+" ms";
    }
    private void chart(JSONArray tests,int metric,int first,String title,String sample) throws JSONException {
        LinearLayout card=box(false);
        card.setBackground(shape(PANEL,19));
        card.setPadding(dp(16),dp(15),dp(16),dp(15));
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);
        lp.topMargin=dp(13);
        charts.addView(card,lp);
        card.addView(text(title,18,WHITE,true),-1,-2);
        TextView subtitle=text(sample,13,SOFT,false);
        subtitle.setPadding(0,dp(3),0,0);
        card.addView(subtitle,-1,-2);
        double[] values=new double[3];
        for(int i=0;i<3;i++) values[i]=tests.getJSONObject(first+i).getJSONObject("stats").getDouble(KEYS[metric]);
        double max=Math.max(values[0],values[1]);
        for(int i=0;i<3;i++) {
            int idx=first+i, color=colorFor(idx);
            String label=NativeRun.TESTS[idx].engine;
            LinearLayout row=box(true);
            row.setPadding(0,dp(i==2?16:13),0,dp(i==2?0:6));
            fill(row,text(label,15,color,true));
            row.addView(text(metricText(values[i],metric),15,WHITE,true));
            card.addView(row,-1,-2);
            if (i<2) card.addView(new Bar(color,max==0?0:values[i]/max),-1,dp(6));
        }
        if (values[0]>0 && values[1]>0) {
            String comparison="Cox / Rust   "+fmt(values[0]/values[1])+"× "+(metric==2?"RSS":"time");
            TextView ratio=text(comparison,14,SOFT,false);
            ratio.setPadding(0,dp(10),0,0);
            card.addView(ratio,-1,-2);
        }
    }

    private void results(JSONObject report) throws JSONException {
        header(false);
        String txt=summary(report);
        add(text("All 10 tests passed",25,LIME,true),21);
        add(text(report.getString("mode")+"   ·   "+report.getInt("rounds")+" rounds   ·   CB2-N",15,SOFT,false),6);
        add(text(report.getString("finished").substring(0,19).replace("T","  ")+" UTC",13,SOFT,false),5);
        if (thermal(report.getJSONArray("conditions"))>=2)
            add(text("Android reported moderate throttling. Let the phone cool before repeating.",14,0xffffbf8e,true),12);
        add(button("Copy report",true,v->app.bridge.copy(txt)),17);
        LinearLayout row=box(true);
        fill(row,button("Share report",false,v->app.bridge.share(txt)));
        row.addView(new View(app),dp(10),1);
        fill(row,button("Save JSON",false,v->app.bridge.save(report.toString())));
        add(row,9);

        JSONArray tests=report.getJSONArray("tests");
        add(text("Cox vs Rust",20,WHITE,true),22);
        LinearLayout picker=box(true);
        picker.setPadding(dp(4),dp(4),dp(4),dp(4));
        picker.setBackground(shape(PANEL,18));
        for(int i=0;i<3;i++) {
            int k=i;
            metrics[i]=button(LABELS[i],false,v->{
                try { selectMetric(tests,k); }
                catch (JSONException e) { fail(e); }
            });
            metrics[i].setTextSize(14);
            metrics[i].setPadding(dp(1),dp(4),dp(1),dp(4));
            metrics[i].setMinHeight(dp(44));
            fill(picker,metrics[i]);
        }
        add(picker,11);
        metricHelp=text("",14,SOFT,false);
        add(metricHelp,10);
        charts=box(false);
        add(charts,0);
        selectMetric(tests,0);
        add(text("AOT programs are precompiled. The VM compiles source each time. Bars compare the two AOT programs in each pair.",14,SOFT,false),12);

        add(text("All measurements",20,WHITE,true),26);
        add(text("In process / total time, then peak RSS. Tap a test for its raw samples.",14,SOFT,false),6);
        for(int i=0;i<tests.length();i++) {
            JSONObject t=tests.getJSONObject(i),s=t.getJSONObject("stats");
            LinearLayout item=box(true);
            fill(item,text(t.getString("name"),15,colorFor(i),true));
            TextView timing=text(ms(s.getDouble("medianInnerMs"))+" / "+ms(s.getDouble("medianMs"))+" ms\n"
                    +size(s.optInt("maxRssKiB")),14,WHITE,false);
            timing.setPadding(dp(7),0,0,0);
            timing.setGravity(Gravity.END);
            item.addView(timing);
            item.setPadding(0,dp(13),0,dp(13));
            add(item,0);
            TextView detail=text(detail(t),14,SOFT,false);
            detail.setPadding(0,dp(2),0,dp(12));
            add(detail,0);
            detail.setVisibility(GONE);
            item.setFocusable(true);
            item.setOnClickListener(v->detail.setVisibility(detail.getVisibility()==VISIBLE?GONE:VISIBLE));
            View line=new View(app);
            line.setBackgroundColor(LINE);
            page.addView(line,-1,dp(1));
        }
        add(text("Run conditions",19,WHITE,true),21);
        add(text(conditions(report),14,SOFT,false),8);
        add(text("Max sampled host PSS   "+size(report.optInt("hostPssMaxKiB")),15,WHITE,true),12);
        add(text("Host PSS measures the Android interface separately. Each test reports its own process peak RSS. Warm-ups are excluded from test medians and peaks.",14,SOFT,false),8);
        add(button("New run",false,v->home(null)),20);
        add(button("Forget result",false,v->{
            new android.app.AlertDialog.Builder(app).setMessage("Remove this saved run?")
                .setNegativeButton("Cancel",null).setPositiveButton("Remove",(d,which)->{
                    store.edit().clear().apply();
                    home(null);
                }).show();
        }),9);
    }
}
