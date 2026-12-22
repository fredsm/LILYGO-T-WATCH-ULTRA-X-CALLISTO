package org.callisto.smartlink;
import android.app.*;
import android.bluetooth.*;
import android.content.*;
import android.os.IBinder;
import java.util.concurrent.atomic.AtomicBoolean;

@SuppressWarnings("MissingPermission")
public final class GatewayService extends Service {
    static final String START="start",ENROLL="enroll",STOP="stop",ADDRESS="address",CHANNEL="smart-link";
    private final AtomicBoolean stopping=new AtomicBoolean();
    private volatile SmartLink link;private volatile Relay relay;private Thread worker;
    private NotificationManager notifications;private static volatile String state="Stopped";
    static String state(){return state;}
    @Override public IBinder onBind(Intent intent){return null;}
    private Notification notification(String text){
        PendingIntent ui=PendingIntent.getActivity(this,1,new Intent(this,MainActivity.class),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        PendingIntent stop=PendingIntent.getService(this,2,new Intent(this,GatewayService.class).setAction(STOP),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        return new Notification.Builder(this,CHANNEL).setSmallIcon(android.R.drawable.ic_menu_share)
            .setContentTitle("CALLISTO Smart Link").setContentText(text).setContentIntent(ui).setOngoing(true)
            .addAction(new Notification.Action.Builder(null,"Stop",stop).build()).build();
    }
    private void report(String text){state=text;if(!stopping.get())notifications.notify(1,notification(text));}
    @Override public int onStartCommand(Intent intent,int flags,int startId){
        if(intent==null||STOP.equals(intent.getAction())){stopSelf();return START_NOT_STICKY;}
        if(worker!=null)return START_NOT_STICKY;
        boolean enroll=ENROLL.equals(intent.getAction());
        if(!enroll&&!START.equals(intent.getAction())){stopSelf();return START_NOT_STICKY;}
        String address=intent.getStringExtra(ADDRESS);
        notifications=getSystemService(NotificationManager.class);
        notifications.createNotificationChannel(new NotificationChannel(CHANNEL,"Smart Link",NotificationManager.IMPORTANCE_LOW));
        startForeground(1,notification(enroll?"Enrollment":"Connecting"));
        worker=new Thread(()->run(address,enroll),"callisto-gateway");worker.start();
        return START_NOT_STICKY; // explicitly restart via UI, never silently after process death
    }
    private void run(String address,boolean enroll){
        try{
            BluetoothAdapter adapter=getSystemService(BluetoothManager.class).getAdapter();
            if(adapter==null||address==null||!BluetoothAdapter.checkBluetoothAddress(address))return;
            BluetoothDevice peer=adapter.getRemoteDevice(address);
            if(enroll){
                try(SmartLink session=new SmartLink(this,peer)){
                    link=session;report("Confirm pairing and Trust phone on watch");
                    if(!stopping.get())session.enroll();
                }finally{link=null;}
                return;
            }
            boolean preferCoc=true;int retry=0;int[] delays={2,5,15,30,60};
            while(!stopping.get()){
                if(peer.getBondState()!=BluetoothDevice.BOND_BONDED){report("Selected watch is not bonded");return;}
                boolean established=false;
                try(SmartLink session=new SmartLink(this,peer)){
                    link=session;if(stopping.get())break;report("Connecting to trusted watch");
                    boolean coc=session.open(preferCoc);established=true;preferCoc=true;
                    report(coc?"Connected via L2CAP CoC":"Connected via GATT");retry=0;
                    try(Relay gateway=new Relay(this,session.limit())){
                        relay=gateway;
                        while(!stopping.get()){
                            // Network metadata is coalesced in the same serialized
                            // record loop; do not send unsolicited application data.
                            byte[] update=gateway.update();if(update!=null)session.send(update);
                            byte[] request=session.receive(500);
                            if(request!=null)session.send(gateway.handle(request));
                        }
                    }finally{relay=null;}
                }catch(Exception error){
                    SmartLink failed=link;
                    // A failed CoC attempt falls back only in a fresh connection;
                    // never replay a potentially delivered request on GATT.
                    if(!established&&failed!=null&&failed.selectedCoc())preferCoc=false;
                    else if(!preferCoc)preferCoc=true;
                }finally{link=null;}
                if(!stopping.get()){report("Waiting to reconnect");Thread.sleep(delays[Math.min(retry++,delays.length-1)]*1000L);}
            }
        }catch(Exception ignored){}finally{if(!stopping.get())stopSelf();}
    }
    @Override public void onDestroy(){
        stopping.set(true);state="Stopped";
        Relay r=relay;if(r!=null)r.close();
        SmartLink l=link;if(l!=null)l.close();
        if(worker!=null)worker.interrupt();
        stopForeground(STOP_FOREGROUND_REMOVE);super.onDestroy();
    }
}
