package org.callisto.smartlink;
import java.io.IOException;
import java.util.Arrays;
final class Wire {
    static final int LIMIT=256, HEADER=8;
    static int u(byte b){return b&255;}
    static int le(byte[] a,int i){return u(a[i])|(u(a[i+1])<<8);}
    static void put(byte[] a,int i,int v){a[i]=(byte)v;a[i+1]=(byte)(v>>8);}
    static void require(boolean ok) throws IOException {if(!ok)throw new IOException("Protocol rejected");}
    static byte[] control(int op,int id,byte[] body){
        byte[] a=new byte[6+body.length];a[0]=1;a[1]=(byte)op;put(a,2,id);put(a,4,body.length);
        System.arraycopy(body,0,a,6,body.length);return a;
    }
    static byte[] ctlBody(byte[] a,int op,int id,int size)throws IOException{
        require(a.length==size+6&&a[0]==1&&u(a[1])==op&&le(a,2)==id&&le(a,4)==size);
        return Arrays.copyOfRange(a,6,a.length);
    }
    static int caps(byte[] a)throws IOException{
        require(a.length==12&&a[0]==1&&a[1]==0&&a[2]==12&&a[3]==0&&le(a,10)==0);
        int f=le(a,4), limit=le(a,6),psm=le(a,8);
        require((f&0x39)==0x39&&(f&6)!=0&&limit>=64&&limit<=LIMIT&&
            ((f&4)!=0?psm>=0x80&&psm<=0xff:psm==0));
        return f;
    }
    static byte[] message(int kind,int service,int op,int id,byte[] body){
        byte[] a=new byte[HEADER+body.length];a[0]=1;a[1]=(byte)kind;a[2]=(byte)service;a[3]=(byte)op;
        put(a,4,id);put(a,6,body.length);System.arraycopy(body,0,a,8,body.length);return a;
    }
    static void request(byte[] a,int max)throws IOException{
        require(a.length>=8&&a.length<=max&&a[0]==1&&a[1]==0x10&&le(a,4)>=2&&le(a,6)==a.length-8);
    }
}
