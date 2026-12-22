package org.callisto.smartlink;
import android.Manifest;
import android.app.Activity;
import android.bluetooth.*;
import android.bluetooth.le.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.os.*;
import android.widget.*;
import java.util.*;

@SuppressWarnings("MissingPermission")
public final class MainActivity extends Activity {
    private TextView status;private Spinner devices;private final ArrayList<BluetoothDevice> choices=new ArrayList<>();
    private ArrayAdapter<String> labels;private BluetoothLeScanner scanner;
    private final Handler handler=new Handler(Looper.getMainLooper());private boolean scanning;
    private final Runnable refresh=new Runnable(){public void run(){status.setText(GatewayService.state());handler.postDelayed(this,1000);}};
    private BluetoothAdapter adapter(){BluetoothManager manager=getSystemService(BluetoothManager.class);return manager==null?null:manager.getAdapter();}
    private boolean permissions(){
        List<String> missing=new ArrayList<>();
        String[] required=Build.VERSION.SDK_INT>=31?new String[]{Manifest.permission.BLUETOOTH_SCAN,Manifest.permission.BLUETOOTH_CONNECT}:
            new String[]{Manifest.permission.ACCESS_FINE_LOCATION};
        for(String p:required)if(checkSelfPermission(p)!=PackageManager.PERMISSION_GRANTED)missing.add(p);
        if(!missing.isEmpty()){requestPermissions(missing.toArray(new String[0]),1);return false;}
        return true;
    }
    @Override public void onCreate(Bundle state){
        super.onCreate(state);
        LinearLayout root=new LinearLayout(this);root.setPadding(24,36,24,24);root.setOrientation(LinearLayout.VERTICAL);
        TextView title=new TextView(this);title.setText("CALLISTO Smart Link");title.setTextSize(26);root.addView(title);
        status=new TextView(this);root.addView(status);
        TextView help=new TextView(this);help.setText("On the watch, open Smart Link > Enroll phone. Scan, select CALLISTO, then enroll. Confirm the matching number and Trust phone on the watch. After enrollment, enable Keep connected, select the bonded watch and start the gateway.");
        root.addView(help);
        devices=new Spinner(this);labels=new ArrayAdapter<>(this,android.R.layout.simple_spinner_dropdown_item,new ArrayList<>());devices.setAdapter(labels);root.addView(devices);
        button(root,"Find watch",()->scan());
        button(root,"Show bonded devices",()->bonded());
        button(root,"Enroll selected watch",()->start(true));
        button(root,"Start HTTPS gateway",()->start(false));
        button(root,"Stop gateway",()->stopService(new Intent(this,GatewayService.class)));
        setContentView(root);
        if(permissions())bonded();
    }
    private void button(LinearLayout root,String text,Runnable action){Button b=new Button(this);b.setText(text);b.setOnClickListener(v->action.run());root.addView(b);}
    private void say(String text){Toast.makeText(this,text,Toast.LENGTH_LONG).show();}
    private void add(BluetoothDevice d){
        if(choices.size()>=16||choices.contains(d))return;
        choices.add(d);String name=d.getName();labels.add((name==null?"BLE device":name)+" — "+d.getAddress());
        String saved=getPreferences(MODE_PRIVATE).getString(GatewayService.ADDRESS,"");
        if(d.getAddress().equals(saved))devices.setSelection(choices.size()-1);
    }
    private void clear(){choices.clear();labels.clear();}
    private void bonded(){
        if(!permissions())return;stopScan();clear();
        BluetoothAdapter a=adapter();if(a==null||!a.isEnabled()){say("Enable Bluetooth");return;}
        for(BluetoothDevice d:a.getBondedDevices())add(d);
    }
    private final ScanCallback callback=new ScanCallback(){
        @Override public void onScanResult(int type,ScanResult result){runOnUiThread(()->{if(scanning)add(result.getDevice());});}
        @Override public void onScanFailed(int code){runOnUiThread(()->{stopScan();say("Scan failed");});}
    };
    private void scan(){
        if(!permissions())return;stopScan();clear();
        BluetoothAdapter a=adapter();if(a==null||!a.isEnabled()){say("Enable Bluetooth");return;}
        scanner=a.getBluetoothLeScanner();if(scanner==null)return;scanning=true;
        try{scanner.startScan(Collections.singletonList(new ScanFilter.Builder().setServiceUuid(new ParcelUuid(SmartLink.SERVICE)).build()),
            new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(),callback);}
        catch(RuntimeException e){stopScan();say("Scan unavailable");return;}
        handler.postDelayed(this::stopScan,12000);
    }
    private void stopScan(){if(scanning&&scanner!=null)try{scanner.stopScan(callback);}catch(RuntimeException ignored){}scanning=false;scanner=null;}
    private void start(boolean enroll){
        if(!permissions())return;int selected=devices.getSelectedItemPosition();
        if(selected<0||selected>=choices.size()){say("Select a watch first");return;}
        BluetoothDevice peer=choices.get(selected);stopScan();
        if(!enroll&&peer.getBondState()!=BluetoothDevice.BOND_BONDED){say("Enroll and confirm watch trust first");return;}
        if(!GatewayService.state().equals("Stopped")){say("Stop the current session first");return;}
        getPreferences(MODE_PRIVATE).edit().putString(GatewayService.ADDRESS,peer.getAddress()).apply();
        if(Build.VERSION.SDK_INT>=33&&checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)!=PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS},2);
        try{startForegroundService(new Intent(this,GatewayService.class).setAction(enroll?GatewayService.ENROLL:GatewayService.START)
            .putExtra(GatewayService.ADDRESS,peer.getAddress()));}catch(RuntimeException e){say("Unable to start Smart Link");}
    }
    @Override protected void onResume(){super.onResume();handler.post(refresh);}
    @Override protected void onPause(){handler.removeCallbacks(refresh);stopScan();super.onPause();}
    @Override protected void onDestroy(){handler.removeCallbacksAndMessages(null);super.onDestroy();}
}
