package org.callisto.smartlink;
import org.junit.Test;
import java.net.InetAddress;
import java.io.IOException;
import static org.junit.Assert.*;
public class WireTest {
    @Test public void requestEnvelope() throws Exception {
        byte[] request=Wire.message(0x10,2,3,2,new byte[]{12,0});
        Wire.request(request,64);assertEquals(2,Wire.le(request,4));assertEquals(2,Wire.le(request,6));
        request[6]=3;
        try {Wire.request(request,64);fail("Invalid length accepted");}catch(IOException expected){}
    }
    @Test public void capabilityNegotiation() throws Exception {
        byte[] cap={1,0,12,0,0x3f,0,0,1,(byte)0x81,0,0,0};
        assertEquals(0x3f,Wire.caps(cap));
        cap[4]=0x1f;
        try {Wire.caps(cap);fail("Missing gateway feature accepted");}catch(IOException expected){}
    }
    @Test public void hostnamePolicy(){
        assertTrue(Relay.hostname("api.open-meteo.com"));
        for(String denied:new String[]{"127.0.0.1","router.local","foo.internal","foo.onion","localhost","-foo.com","a..com","https://a.com","foo.com:443","a.com@b.com"})
            assertFalse(denied,Relay.hostname(denied));
    }
    @Test public void publicDestinationPolicy() throws Exception {
        assertTrue(Relay.publicV4(InetAddress.getByAddress(new byte[]{8,8,8,8})));
        for(String denied:new String[]{"0.0.0.0","127.0.0.1","10.0.0.1","172.16.0.1","192.168.1.1","169.254.169.254","100.64.0.1","192.0.2.1","198.18.0.1","198.51.100.1","203.0.113.1","224.0.0.1","255.255.255.255","::1"})
            assertFalse(denied,Relay.publicV4(InetAddress.getByName(denied)));
    }
}
