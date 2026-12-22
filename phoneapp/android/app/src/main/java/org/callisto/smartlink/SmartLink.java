package org.callisto.smartlink;
import android.bluetooth.*;
import android.content.Context;
import android.os.Build;
import java.io.*;
import java.util.*;
import java.util.concurrent.*;
import static org.callisto.smartlink.Wire.*;

@SuppressWarnings("MissingPermission")
final class SmartLink implements AutoCloseable {
    static UUID uuid(String suffix){return UUID.fromString("b2c576a6-53a9-42e1-8c57-42d3faa7"+suffix);}
    static final UUID SERVICE=uuid("e43c"),CAP=uuid("e43d"),CONTROL=uuid("e43e"),RX=uuid("e43f"),TX=uuid("e440"),
        CCCD=UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    private final Context context;private final BluetoothDevice device;
    private final ArrayBlockingQueue<Event> events=new ArrayBlockingQueue<>(4);
    private final ArrayBlockingQueue<byte[]> controls=new ArrayBlockingQueue<>(4),incoming=new ArrayBlockingQueue<>(24);
    private final ScheduledExecutorService timer=Executors.newSingleThreadScheduledExecutor();
    private volatile BluetoothGatt gatt;private volatile BluetoothSocket coc;private volatile boolean stopped;
    private BluetoothGattCharacteristic control,rx;private int limit,sendId,receiveId;private boolean usingCoc;
    private byte[] partial;private int partialId,partialUsed;private long partialDeadline;
    static final class Event {
        final int kind,status;final UUID uuid;final byte[] value;
        Event(int k,int s,UUID u,byte[] v){kind=k;status=s;uuid=u;value=v;}
    }
    SmartLink(Context c,BluetoothDevice d){context=c;device=d;}
    private void offer(Event e){if(!events.offer(e))close();}
    private void indication(BluetoothGattCharacteristic ch,byte[] bytes){
        if(bytes==null||bytes.length>20){close();return;}
        if(ch.getUuid().equals(CONTROL)){if(!controls.offer(bytes.clone()))close();}
        else if(ch.getUuid().equals(TX)){if(!incoming.offer(bytes.clone()))close();}
    }
    private final BluetoothGattCallback cb=new BluetoothGattCallback(){
        @Override public void onConnectionStateChange(BluetoothGatt g,int status,int state){
            if(status==0&&state==BluetoothProfile.STATE_CONNECTED)offer(new Event(1,0,null,null));
            else close();
        }
        @Override public void onServicesDiscovered(BluetoothGatt g,int status){offer(new Event(2,status,null,null));}
        @Override public void onCharacteristicRead(BluetoothGatt g,BluetoothGattCharacteristic ch,int status){
            if(Build.VERSION.SDK_INT<33)offer(new Event(3,status,ch.getUuid(),ch.getValue()==null?null:ch.getValue().clone()));
        }
        @Override public void onCharacteristicRead(BluetoothGatt g,BluetoothGattCharacteristic ch,byte[] bytes,int status){
            offer(new Event(3,status,ch.getUuid(),bytes.clone()));
        }
        @Override public void onCharacteristicWrite(BluetoothGatt g,BluetoothGattCharacteristic ch,int status){offer(new Event(4,status,ch.getUuid(),null));}
        @Override public void onDescriptorWrite(BluetoothGatt g,BluetoothGattDescriptor d,int status){offer(new Event(5,status,d.getCharacteristic().getUuid(),null));}
        @Override public void onCharacteristicChanged(BluetoothGatt g,BluetoothGattCharacteristic ch){
            if(Build.VERSION.SDK_INT<33)indication(ch,ch.getValue());
        }
        @Override public void onCharacteristicChanged(BluetoothGatt g,BluetoothGattCharacteristic ch,byte[] bytes){indication(ch,bytes);}
    };
    private Event event(int kind,UUID uuid,long ms)throws Exception{
        long end=android.os.SystemClock.elapsedRealtime()+ms;
        while(!stopped&&android.os.SystemClock.elapsedRealtime()<end){
            Event e=events.poll(200,TimeUnit.MILLISECONDS);
            if(e!=null){require(e.kind==kind&&Objects.equals(e.uuid,uuid));return e;}
        }
        throw new IOException("Bluetooth timeout");
    }
    private void success(int kind,UUID uuid)throws Exception{require(event(kind,uuid,8000).status==0);}
    private BluetoothGatt connect()throws Exception{
        require(!stopped);
        BluetoothGatt g=device.connectGatt(context,false,cb,BluetoothDevice.TRANSPORT_LE);
        require(g!=null);gatt=g;
        if(stopped){g.close();throw new IOException("Stopped");}
        success(1,null);return g;
    }
    // A one-shot enrollment connection only. The user confirms numeric
    // comparison and Trust phone on the watch. No data service is attempted.
    void enroll()throws Exception{
        connect();
        long end=android.os.SystemClock.elapsedRealtime()+60000;
        while(!stopped&&android.os.SystemClock.elapsedRealtime()<end)Thread.sleep(200);
    }
    private BluetoothGattCharacteristic characteristic(BluetoothGattService s,UUID id)throws IOException{
        BluetoothGattCharacteristic ch=s.getCharacteristic(id);require(ch!=null);return ch;
    }
    private void subscribe(BluetoothGattCharacteristic ch)throws Exception{
        require(gatt.setCharacteristicNotification(ch,true));
        BluetoothGattDescriptor d=ch.getDescriptor(CCCD);require(d!=null);
        byte[] value=BluetoothGattDescriptor.ENABLE_INDICATION_VALUE;
        if(Build.VERSION.SDK_INT>=33)require(gatt.writeDescriptor(d,value)==0);
        else {d.setValue(value);require(gatt.writeDescriptor(d));}
        success(5,ch.getUuid());
    }
    private void write(BluetoothGattCharacteristic ch,byte[] bytes)throws Exception{
        require(!stopped);
        if(Build.VERSION.SDK_INT>=33)require(gatt.writeCharacteristic(ch,bytes,BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT)==0);
        else {ch.setWriteType(BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT);ch.setValue(bytes);require(gatt.writeCharacteristic(ch));}
        success(4,ch.getUuid());
    }
    private byte[] awaitControl(int op,int id,int size)throws Exception{
        long end=android.os.SystemClock.elapsedRealtime()+8000;
        while(!stopped&&android.os.SystemClock.elapsedRealtime()<end){
            byte[] a=controls.poll(200,TimeUnit.MILLISECONDS);if(a!=null)return ctlBody(a,op,id,size);
        }throw new IOException("Control timeout");
    }
    boolean open(boolean preferCoc)throws Exception{
        require(device.getBondState()==BluetoothDevice.BOND_BONDED);
        BluetoothGatt g=connect();require(g.discoverServices());success(2,null);
        BluetoothGattService svc=g.getService(SERVICE);require(svc!=null);
        BluetoothGattCharacteristic cap=characteristic(svc,CAP);
        control=characteristic(svc,CONTROL);rx=characteristic(svc,RX);
        BluetoothGattCharacteristic tx=characteristic(svc,TX);
        // Secure watch-side bond verification can complete after ACL connect.
        byte[] peer=null;
        for(int i=0;i<8&&!stopped;i++){
            require(g.readCharacteristic(cap));Event e=event(3,CAP,8000);
            if(e.status==0){peer=e.value;break;}Thread.sleep(350);
        }
        require(peer!=null);int flags=caps(peer);
        subscribe(control);subscribe(tx);
        int requested=flags&0x3f;
        if(!preferCoc)requested&=~4;
        require((requested&6)!=0);
        byte[] hello=peer.clone();put(hello,4,requested);if((requested&4)==0)put(hello,8,0);
        write(control,control(1,1,hello));byte[] common=awaitControl(2,1,12);
        int commonFlags=caps(common);
        require((commonFlags&~requested)==0&&le(common,6)<=le(hello,6));
        usingCoc=(commonFlags&4)!=0;int choice=usingCoc?2:1;
        require(usingCoc?le(common,8)==le(peer,8):(commonFlags&2)!=0);
        write(control,control(3,2,new byte[]{(byte)choice}));
        byte[] selection=awaitControl(4,2,4);limit=le(selection,2);
        require(selection[0]==0&&u(selection[1])==choice&&limit==le(common,6));
        if(usingCoc){
            Thread.sleep(100); // allow link-level Status confirmation to reach watch UI
            BluetoothSocket socket=device.createL2capChannel(le(common,8));coc=socket;
            if(stopped){socket.close();throw new IOException("Stopped");}
            ScheduledFuture<?> deadline=timer.schedule(this::close,9,TimeUnit.SECONDS);
            try{socket.connect();}finally{deadline.cancel(false);}
            Thread reader=new Thread(()->readCoc(socket),"callisto-coc-reader");reader.start();
        }
        byte[] probe=receive(10000);
        require(Arrays.equals(probe,new byte[]{1,1,1,0}));send(new byte[]{1,2,1,0});
        return usingCoc;
    }
    private static void readExact(InputStream in,byte[] b)throws IOException{
        int at=0;while(at<b.length){int n=in.read(b,at,b.length-at);if(n<=0)throw new EOFException();at+=n;}
    }
    private void readCoc(BluetoothSocket socket){
        try{
            InputStream in=socket.getInputStream();
            while(!stopped){
                byte[] h=new byte[4];readExact(in,h);int id=le(h,0),n=le(h,2);
                require(id>receiveId&&n>0&&n<=limit);
                byte[] b=new byte[n];
                ScheduledFuture<?> deadline=timer.schedule(this::close,10,TimeUnit.SECONDS);
                try{readExact(in,b);}finally{deadline.cancel(false);}
                receiveId=id;
                require(incoming.offer(b,5,TimeUnit.SECONDS));
            }
        }catch(Exception e){close();}
    }
    byte[] receive(long ms)throws Exception{
        long end=android.os.SystemClock.elapsedRealtime()+ms;
        while(!stopped&&android.os.SystemClock.elapsedRealtime()<end){
            byte[] b=incoming.poll(Math.min(200,Math.max(1,end-android.os.SystemClock.elapsedRealtime())),TimeUnit.MILLISECONDS);
            if(usingCoc){if(b!=null)return b;continue;}
            if(partial!=null&&android.os.SystemClock.elapsedRealtime()>partialDeadline)throw new IOException("Fragment deadline");
            if(b==null)continue;
            require(b.length>6&&b.length<=20);
            int id=le(b,0),offset=le(b,2),size=le(b,4),n=b.length-6;
            require(size>0&&size<=limit&&id>receiveId&&offset+n<=size);
            if(partial==null){require(offset==0);partial=new byte[size];partialId=id;partialUsed=0;partialDeadline=android.os.SystemClock.elapsedRealtime()+10000;}
            require(id==partialId&&size==partial.length&&offset==partialUsed);
            System.arraycopy(b,6,partial,offset,n);partialUsed+=n;
            if(partialUsed==size){byte[] done=partial;partial=null;receiveId=id;return done;}
        }
        if(stopped)throw new IOException("Disconnected");
        return null;
    }
    void send(byte[] body)throws Exception{
        require(!stopped&&sendId<65535&&body.length>0&&body.length<=limit);int id=++sendId;
        if(usingCoc){
            byte[] record=new byte[body.length+4];put(record,0,id);put(record,2,body.length);System.arraycopy(body,0,record,4,body.length);
            ScheduledFuture<?> deadline=timer.schedule(this::close,9,TimeUnit.SECONDS);
            try{coc.getOutputStream().write(record);}finally{deadline.cancel(false);}
        }else for(int at=0;at<body.length;){
            int n=Math.min(14,body.length-at);byte[] b=new byte[6+n];put(b,0,id);put(b,2,at);put(b,4,body.length);
            System.arraycopy(body,at,b,6,n);write(rx,b);at+=n;
        }
    }
    int limit(){return limit;}
    boolean selectedCoc(){return usingCoc;}
    @Override public synchronized void close(){
        if(stopped)return;stopped=true;
        BluetoothSocket socket=coc;if(socket!=null)try{socket.close();}catch(IOException ignored){}
        BluetoothGatt g=gatt;if(g!=null)try{g.disconnect();g.close();}catch(RuntimeException ignored){}
        timer.shutdownNow();
    }
}
