// SPDX-License-Identifier: GPL-3.0-only
package main

import (
    "archive/zip"
    "crypto/sha256"
    "encoding/hex"
    "encoding/json"
    "errors"
    "flag"
    "fmt"
    "io"
    "os"
    "path/filepath"
    "strings"
)
type Source struct { Name, Archive, Plugin, PluginHash string }
type Manifest struct { Sources []Source; Packs map[string]string; Output string }

func hash(r io.Reader) (string,error) {
    h:=sha256.New()
    if _,err:=io.Copy(h,r);err!=nil{return "",err}
    return hex.EncodeToString(h.Sum(nil)),nil
}
func fileHash(path string)(string,error){
    f,err:=os.Open(path);if err!=nil{return "",err};defer f.Close()
    return hash(f)
}
func recognize(path string,sources []Source)(map[string]bool,error){
    found:=map[string]bool{}
    sum,err:=fileHash(path);if err!=nil{return found,err}
    for _,s:=range sources{if sum==s.Archive || sum==s.PluginHash{found[s.Name]=true;return found,nil}}
    if !strings.EqualFold(filepath.Ext(path),".zip"){return found,nil}
    z,err:=zip.OpenReader(path);if err!=nil{return found,err};defer z.Close()
    for _,f:=range z.File{
        for _,s:=range sources{
            if !strings.EqualFold(filepath.Base(filepath.FromSlash(f.Name)),s.Plugin) || f.UncompressedSize64>32<<20{continue}
            stream,err:=f.Open();if err!=nil{return found,err}
            digest,err:=hash(io.LimitReader(stream,32<<20));stream.Close()
            if err!=nil{return found,err};if digest==s.PluginHash{found[s.Name]=true}
        }
    }
    return found,nil
}
func addPack(out *zip.Writer,path,digest string,seen map[string]bool)error{
    got,err:=fileHash(path);if err!=nil{return err};if got!=digest{return fmt.Errorf("damaged pack: %s",filepath.Base(path))}
    pack,err:=zip.OpenReader(path);if err!=nil{return err};defer pack.Close()
    for _,entry:=range pack.File{
        if seen[entry.Name]{return fmt.Errorf("duplicate packaged file %s",entry.Name)}
        seen[entry.Name]=true
        if err:=out.Copy(entry);err!=nil{return err}
    }
    return nil
}
func activate()error{
    exe,err:=os.Executable();if err!=nil{return err};base:=filepath.Dir(exe)
    root:=flag.String("kit",base,"kit directory")
    folder:=flag.String("sources","","source download folder")
    output:=flag.String("output","","install ZIP destination")
    flag.Parse()
    var m Manifest
    raw,err:=os.ReadFile(filepath.Join(*root,"Packs","manifest.json"));if err!=nil{return err}
    if err=json.Unmarshal(raw,&m);err!=nil{return err}
    if *folder==""{*folder=filepath.Join(*root,"Sources")}
    if *output==""{*output=filepath.Join(*root,m.Output)}
    entries,err:=os.ReadDir(*folder);if err!=nil{return err}
    enabled:=map[string]bool{}
    for _,entry:=range entries{
        if entry.IsDir(){continue}
        switch strings.ToLower(filepath.Ext(entry.Name())){case ".rar",".7z",".zip",".esp",".esm": default:continue}
        found,err:=recognize(filepath.Join(*folder,entry.Name()),m.Sources);if err!=nil{return err}
        if len(found)==0{return fmt.Errorf("unrecognized source %q. Use an original supported download or its original plugin",entry.Name())}
        for name:=range found{enabled[name]=true}
    }
    if len(enabled)==0{return errors.New("put one or both original downloads in Sources, then run Activate again")}
    selected:=[]string{"Core"}
    if enabled["Skills"]{selected=append(selected,"WithSkills","Skills");fmt.Println("Enabled Jokerine's 13 skill books")}else{selected=append(selected,"WithoutSkills")}
    if enabled["Library"]{selected=append(selected,"Library");fmt.Println("Enabled 366 Library Project book records")}
    tmp,err:=os.CreateTemp(filepath.Dir(*output),".readable-books-*.tmp");if err!=nil{return err}
    defer os.Remove(tmp.Name());defer tmp.Close()
    out:=zip.NewWriter(tmp);seen:=map[string]bool{}
    for _,pack:=range selected{
        if err=addPack(out,filepath.Join(*root,"Packs",pack+".zip"),m.Packs[pack],seen);err!=nil{return err}
    }
    if err=out.Close();err!=nil{return err}
    if err=tmp.Sync();err!=nil{return err}
    if err=tmp.Close();err!=nil{return err}
    if err=os.Rename(tmp.Name(),*output);err!=nil{return err}
    fmt.Println("Install this ZIP in your mod manager:",*output)
    return nil
}
func main(){if err:=activate();err!=nil{fmt.Fprintln(os.Stderr,err);os.Exit(1)}}
