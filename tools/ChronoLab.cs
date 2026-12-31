// SPDX-License-Identifier: GPL-3.0-or-later
// WaveCue #371 standalone timing runner. Native C++ engine, FFmpeg decoding.
using System;
using System.IO;
using System.Text;
using System.Diagnostics;
using System.Globalization;
using System.Collections.Generic;

public static class ChronoLab {
    static readonly CultureInfo CI=CultureInfo.InvariantCulture;
    static string Num(double x){return x.ToString("0.00000000",CI);}
    static string Q(string s){return "\""+s+"\"";}
    static string[] nativeNames={
        "duration_s","sample_rate_hz","channels","pcm_read_s","pcm_convert_s",
        "stream_s","finish_v3_s","finish_k1_s","finish_v4_s","analysis_incl_read_s",
        "v3_score","k1_promotion","v3_level","k1_level","v4_score","v4_promotion","v4_level"
    };
    static double decode,cpu,nativeWall;
    static string[] RunNative(string exe,string tmp,Stopwatch timer,out string status) {
        status="native_error";
        int remain=120000-(int)Math.Min(120000,timer.ElapsedMilliseconds);
        if(remain<=0){status="analysis_timeout";return null;}
        ProcessStartInfo p=new ProcessStartInfo(exe,Q(tmp));
        p.UseShellExecute=false;p.CreateNoWindow=true;p.RedirectStandardOutput=true;
        Stopwatch clock=Stopwatch.StartNew();
        using(Process proc=Process.Start(p)){
            if(!proc.WaitForExit(remain)){
                try{proc.Kill();proc.WaitForExit(3000);}catch{}
                nativeWall=clock.Elapsed.TotalSeconds;status="analysis_timeout";return null;
            }
            string line=proc.StandardOutput.ReadToEnd().Trim();
            nativeWall=clock.Elapsed.TotalSeconds;
            if(proc.ExitCode!=0)return null;
            string[] fields=line.Split(',');
            if(fields.Length!=nativeNames.Length){status="invalid_native_output";return null;}
            for(int i=0;i<fields.Length;i++){
                double value;
                if(!Double.TryParse(fields[i],NumberStyles.Float,CI,out value)||
                   Double.IsNaN(value)||Double.IsInfinity(value)){
                    status="invalid_native_output";return null;
                }
            }
            status="ok";return fields;
        }
    }
    static string Scan(string ffmpeg,string native,string path,double expected,Stopwatch timer,out string[] values){
        values=null;
        if(!File.Exists(path))return "missing";
        string tmp=Path.GetTempFileName();
        try{
            // Preserve the source sample rate and channel count: #371
            // internally converts the first two channels (duplicates mono).
            ProcessStartInfo p=new ProcessStartInfo(ffmpeg,
                "-nostdin -v error -y -i "+Q(path)+" -map 0:a:0 -vn -t "+
                Num(expected+5)+" -c:a pcm_s16le -fs 536870912 -f wav "+Q(tmp));
            p.UseShellExecute=false;p.CreateNoWindow=true;
            Stopwatch clock=Stopwatch.StartNew();
            using(Process proc=Process.Start(p)){
                if(!proc.WaitForExit(90000)){
                    try{proc.Kill();proc.WaitForExit(3000);}catch{}
                    decode=clock.Elapsed.TotalSeconds;return "decode_timeout";
                }
                decode=clock.Elapsed.TotalSeconds;
                try{cpu=proc.TotalProcessorTime.TotalSeconds;}catch{}
                if(proc.ExitCode!=0)return "decode_error";
            }
            string status;
            values=RunNative(native,tmp,timer,out status);
            if(status=="ok"&&Math.Abs(Double.Parse(values[0],CI)-expected)>2)
                return "duration_mismatch";
            return status;
        }finally{try{File.Delete(tmp);}catch{}}
    }
    public static int Run(string manifest,string low,string test,string ffmpeg,string output) {
        string native=Path.Combine(Path.GetDirectoryName(manifest),"Chrono371.exe");
        if(!File.Exists(native))throw new FileNotFoundException("Chrono371.exe absent. Extraire le ZIP complet.",native);
        string[] lines=File.ReadAllLines(manifest,Encoding.UTF8);
        if(lines.Length!=12)throw new Exception("Liste incorrecte.");
        int ok=0,fast=0;List<double> totals=new List<double>();
        using(StreamWriter w=new StreamWriter(new FileStream(output,FileMode.CreateNew,FileAccess.Write,FileShare.Read),new UTF8Encoding(true))){
            w.AutoFlush=true;
            w.WriteLine("sample,format,status,expected_duration_s,source_bytes,ffmpeg_wall_s,ffmpeg_cpu_s,native_wall_s,"+
                        String.Join(",",nativeNames)+",finish_s,total_s,under_3s");
            for(int i=0;i<lines.Length;i++){
                string[] f=lines[i].Split('\t');
                if(f.Length!=15||(f[0]!="energy2"&&f[0]!="energy3")||Path.GetFileName(f[1])!=f[1])
                    throw new Exception("Liste incorrecte.");
                string path=Path.Combine(f[0]=="energy2"?low:test,f[1]);
                double expected=Double.Parse(f[2],CI);
                if(expected<=0||expected>3600)throw new Exception("Duree incorrecte.");
                string ext=Path.GetExtension(path).ToLowerInvariant().TrimStart('.');
                Console.Write("["+(i+1)+"/12] "+ext+" "+Math.Round(expected)+" s  ");
                long size=0;decode=nativeWall=0;cpu=-1;
                string status="error";string[] v=null;
                Stopwatch timer=Stopwatch.StartNew();
                try {
                    if(File.Exists(path))size=new FileInfo(path).Length;
                    status=Scan(ffmpeg,native,path,expected,timer,out v);
                }catch(Exception ex){status="error_"+ex.GetType().Name;}
                double total=timer.Elapsed.TotalSeconds;
                List<string> row=new List<string>();
                row.AddRange(new string[]{(i+1).ToString(CI),ext,status,Num(expected),size.ToString(CI),Num(decode),
                    cpu<0?"":Num(cpu),Num(nativeWall)});
                string finish="",below="";
                if(v!=null&&v.Length==nativeNames.Length){
                    row.AddRange(v);
                    finish=Num(Double.Parse(v[6],CI)+Double.Parse(v[7],CI)+Double.Parse(v[8],CI));
                }else for(int j=0;j<nativeNames.Length;j++)row.Add("");
                if(status=="ok"){below=total<3?"1":"0";ok++;if(total<3)fast++;totals.Add(total);}
                row.Add(finish);row.Add(Num(total));row.Add(below);
                w.WriteLine(String.Join(",",row.ToArray()));
                string a=v==null?"--":Double.Parse(v[9],CI).ToString("0.00",CI);
                Console.WriteLine(status+" | FFmpeg "+decode.ToString("0.00",CI)+" s | analyse "+a+
                                  " s | total "+total.ToString("0.00",CI)+" s");
            }
        }
        if(ok>0){
            totals.Sort();double med=(totals[(ok-1)/2]+totals[ok/2])/2;
            double sum=0;foreach(double t in totals)sum+=t;
            Console.WriteLine("Moyenne : "+(sum/ok).ToString("0.00",CI)+" s | Mediane : "+med.ToString("0.00",CI)+
                              " s | Sous 3 s : "+fast+"/"+ok+" | Erreurs : "+(12-ok));
        }
        return ok;
    }
}
