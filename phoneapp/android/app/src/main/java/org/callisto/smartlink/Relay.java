package org.callisto.smartlink;
import android.content.Context;
import android.net.*;
import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicBoolean;
import static org.callisto.smartlink.Wire.*;

// Not a VPN, HTTP proxy or phone LAN gateway. Only one explicitly requested
// public DNS destination on TLS port 443 over the current validated network.
final class Relay implements AutoCloseable {
    private final ConnectivityManager cm;
    private final ScheduledExecutorService watchdog=Executors.newSingleThreadScheduledExecutor();
    private final ExecutorService resolver=Executors.newSingleThreadExecutor();
    private volatile Socket socket;private volatile Network socketNetwork;private volatile boolean stopped;
    private boolean offered;private int lastFlags=-1,controlId=1,relayId=1;
    private final int limit;
    private final AtomicBoolean networkChanged=new AtomicBoolean(true);
    private final ConnectivityManager.NetworkCallback callback=new ConnectivityManager.NetworkCallback(){
        @Override public void onAvailable(Network n){networkChanged.set(true);}
        @Override public void onCapabilitiesChanged(Network n,NetworkCapabilities caps){networkChanged.set(true);}
        @Override public void onLost(Network n){
            networkChanged.set(true);
            if(n.equals(socketNetwork))closeSocket();
        }
    };
    Relay(Context c,int max){
        cm=c.getSystemService(ConnectivityManager.class);limit=max;
        cm.registerDefaultNetworkCallback(callback);
    }
    static boolean hostname(String host){
        if(host.length()<3||host.length()>95||!host.matches("[a-z0-9-]+(\\.[a-z0-9-]+)+"))return false;
        String[] labels=host.split("\\.");String tld=labels[labels.length-1];
        if(!tld.matches("[a-z]{2,63}")||Arrays.asList("local","localhost","internal","onion").contains(tld))return false;
        for(String s:labels)if(s.length()>63||s.startsWith("-")||s.endsWith("-"))return false;
        return true;
    }
    static boolean publicV4(InetAddress ip){
        if(!(ip instanceof Inet4Address))return false; // initial policy: IPv4 only
        byte[] b=ip.getAddress();int a=u(b[0]),c=u(b[1]),d=u(b[2]);
        return a>0&&a<224&&a!=10&&a!=127&&
            !(a==100&&c>=64&&c<=127)&&!(a==169&&c==254)&&!(a==172&&c>=16&&c<=31)&&
            !(a==192&&(c==168||c==0||(c==88&&d==99)))&&!(a==198&&(c==18||c==19||(c==51&&d==100)))&&
            !(a==203&&c==0&&d==113);
    }
    private int flags(Network net){
        if(net==null)return 0;
        NetworkCapabilities c=cm.getNetworkCapabilities(net);if(c==null)return 0;
        int f=1;
        if(c.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)){
            f|=2;if(c.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)&&c.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN))f|=4;
        }
        if(c.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR))f|=8;
        if(c.hasTransport(NetworkCapabilities.TRANSPORT_WIFI))f|=16;
        if(!c.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED))f|=32;
        return f;
    }
    private int currentFlags(){
        Network n=cm.getActiveNetwork();int f=flags(n);
        if(socketNetwork!=null&&(!socketNetwork.equals(n)||(f&4)==0))closeSocket();
        return f;
    }
    private byte[] snapshot(int flags){return new byte[]{0,1,0,(byte)flags};}
    byte[] update(){
        if(!networkChanged.getAndSet(false))return null;
        int now=currentFlags();
        if(!offered||now==lastFlags)return null;
        lastFlags=now;return message(0x12,1,1,0,snapshot(now));
    }
    private byte[] status(int code){return new byte[]{(byte)code};}
    byte[] handle(byte[] a)throws Exception{
        request(a,limit);int service=u(a[2]),op=u(a[3]),id=le(a,4);
        byte[] b=Arrays.copyOfRange(a,8,a.length),result;
        if(service==1){
            require(op==1&&id>controlId&&b.length==0);controlId=id;
            lastFlags=currentFlags();offered=true;result=snapshot(lastFlags);
        }else if(service==2){
            require(offered&&id>relayId&&op>=1&&op<=4);relayId=id;
            try {
                switch(op){
                    case 1: result=open(b);break;
                    case 2: result=write(b);break;
                    case 3: result=read(b);break;
                    case 4: require(b.length==0);closeSocket();result=status(0);break;
                    default:throw new IOException();
                }
            }catch(IOException|ExecutionException|TimeoutException e){closeSocket();result=status(4);}
        }else {throw new IOException("Unsupported service");}
        return message(0x11,service,op,id,result);
    }
    private byte[] open(byte[] b)throws Exception{
        if(socket!=null||stopped)return status(1);
        String host=new String(b,StandardCharsets.US_ASCII);if(!hostname(host))return status(1);
        Network network=cm.getActiveNetwork();
        if((flags(network)&4)==0)return status(2);
        // Resolve on the chosen Android network; no re-resolution on connect.
        Future<InetAddress[]> future=resolver.submit(()->network.getAllByName(host));
        InetAddress[] addresses;
        try{addresses=future.get(4,TimeUnit.SECONDS);}finally{future.cancel(true);}
        InetAddress selected=null;
        for(InetAddress address:addresses){
            if(address instanceof Inet4Address){if(!publicV4(address))return status(1);if(selected==null)selected=address;}
        }
        if(selected==null)return status(2);
        if(stopped||!network.equals(cm.getActiveNetwork())||(flags(network)&4)==0)return status(2);
        Socket s=network.getSocketFactory().createSocket();
        synchronized(this){if(stopped){s.close();return status(2);}socket=s;socketNetwork=network;}
        try{s.connect(new InetSocketAddress(selected,443),4000);s.setSoTimeout(400);s.setTcpNoDelay(true);}
        catch(IOException e){closeSocket();return status(4);}
        if((currentFlags()&4)==0||socket!=s)return status(2);
        return status(0);
    }
    private byte[] write(byte[] b)throws IOException{
        require(b.length>0);Socket s=socket;
        if(s==null||(currentFlags()&4)==0||socket!=s)return status(2);
        ScheduledFuture<?> timeout=watchdog.schedule(()->closeExact(s),5,TimeUnit.SECONDS);
        try{s.getOutputStream().write(b);return socket==s?status(0):status(4);}
        finally{timeout.cancel(false);}
    }
    private byte[] read(byte[] b)throws IOException{
        require(b.length==2);int n=le(b,0);require(n>0&&n<=limit-9);
        Socket s=socket;if(s==null||(currentFlags()&4)==0||socket!=s)return status(2);
        byte[] result=new byte[n+1];int count;
        try{count=s.getInputStream().read(result,1,n);}
        catch(SocketTimeoutException e){return status(0);}
        if(count<0)return status(5);return Arrays.copyOf(result,count+1);
    }
    private synchronized void closeExact(Socket expected){if(socket==expected)closeSocket();}
    private synchronized void closeSocket(){
        Socket s=socket;socket=null;socketNetwork=null;
        if(s!=null)try{s.close();}catch(IOException ignored){}
    }
    @Override public synchronized void close(){if(stopped)return;stopped=true;closeSocket();
        cm.unregisterNetworkCallback(callback);watchdog.shutdownNow();resolver.shutdownNow();}
}
