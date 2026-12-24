// Test-only reference caller. Link directly against unmodified published
// earshot 1.2.2 with default std and alloc, not libm.
use std::io::{self, Read, Write};
fn main() -> io::Result<()> {
    let mut detector=earshot::Detector::default();
    let mut input=io::stdin().lock();
    let mut output=io::BufWriter::new(io::stdout().lock());
    let mut raw=[0u8;512];let mut f=[0f32;256];
    loop {
        let mut i=0;while i<512 {let n=input.read(&mut raw[i..])?;if n==0 {
            return if i==0 {Ok(())} else {Err(io::Error::new(io::ErrorKind::UnexpectedEof,"partial frame"))};
        } i+=n;}
        for i in 0..256 {f[i]=i16::from_le_bytes([raw[i*2],raw[i*2+1]]) as f32 /32768.0;}
        writeln!(output,"{:.10}",detector.predict_f32(&f))?;
    }
}