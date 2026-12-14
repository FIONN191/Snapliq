import AppKit

@main struct ScreenshotWorkflowTests {
    static func fixture() -> CGImage {
        let bitmap=NSBitmapImageRep(bitmapDataPlanes:nil,pixelsWide:1200,pixelsHigh:800,bitsPerSample:8,
            samplesPerPixel:4,hasAlpha:true,isPlanar:false,colorSpaceName:.deviceRGB,bytesPerRow:0,bitsPerPixel:0)!
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current=NSGraphicsContext(bitmapImageRep:bitmap)
        NSColor.white.setFill()
        NSRect(x:0,y:0,width:1200,height:800).fill()
        for (text,y,size) in [("File Edit View",755,20),("春季旅行计划",535,78),("Design Review",180,52)] {
            (text as NSString).draw(at:.init(x:120,y:y),withAttributes:[
                .font:NSFont.systemFont(ofSize:CGFloat(size),weight:.medium),.foregroundColor:NSColor.black])
        }
        NSGraphicsContext.restoreGraphicsState()
        return bitmap.cgImage!
    }
    static func check(_ ok:Bool,_ message:String){
        if !ok{fputs("FAIL: \(message)\n",stderr);exit(1)}
    }
    static func checkDisk(_ folder:URL,image:CGImage)throws {
        let fm=FileManager.default
        let root=folder.appendingPathComponent("Snapliq test "+UUID().uuidString,isDirectory:true)
        try fm.createDirectory(at:root,withIntermediateDirectories:false)
        defer{try? fm.removeItem(at:root)}
        let name="春季旅行计划_20261214_120000_000.png"
        let original=root.appendingPathComponent(name)
        let sentinel=Data("existing screenshot".utf8)
        try sentinel.write(to:original,options:.withoutOverwriting)
        let lock=NSLock()
        var saved=[URL](),errors=[String]()
        DispatchQueue.concurrentPerform(iterations:12){_ in
            do{
                let url=try CaptureBackend.save(image,to:root,fileName:name)
                lock.lock();saved.append(url);lock.unlock()
            }catch{lock.lock();errors.append(String(describing:error));lock.unlock()}
        }
        check(errors.isEmpty,"Concurrent save errors: \(errors)")
        check(Set(saved).count==12 && !saved.contains(original),"Duplicate name or reuse")
        check(try Data(contentsOf:original)==sentinel,"Original was overwritten")
        let names=try fm.contentsOfDirectory(atPath:root.path)
        check(!names.contains{$0.hasPrefix(".snapliq-")},"Leaked temporary file")
        for url in saved {
            let decoded=NSBitmapImageRep(data:try Data(contentsOf:url))
            check(decoded?.pixelsWide==image.width && decoded?.pixelsHigh==image.height,"Bad PNG")
        }
        check(CaptureBackend.availableURL(original).lastPathComponent.contains("_14.png"),"Next suffix")
        for bad in ["../outside.png","file.jpg","/file.png"] {
            do{_ = try CaptureBackend.save(image,to:root,fileName:bad);check(false,"Invalid path: "+bad)}catch{}
        }
        let missing=root.appendingPathComponent("disconnected",isDirectory:true)
        do{_ = try CaptureBackend.save(image,to:missing,fileName:name);check(false,"Missing drive")}catch{}
        print("PASS \(folder.path) · 12 concurrent identical names, original intact, decoded PNGs, no temp files, invalid paths and missing volume")
    }
    @MainActor static func main() async throws {
        let app=NSApplication.shared;app.setActivationPolicy(.accessory)
        let domain="com.snapliq.tests.screenshot"
        check(Bundle.main.bundleIdentifier==domain,"Must use isolated app")
        let defaults=UserDefaults.standard,previous=defaults.persistentDomain(forName:domain)
        defaults.removePersistentDomain(forName:domain)
        defer{
            defaults.removePersistentDomain(forName:domain)
            if let previous{defaults.setPersistentDomain(previous,forName:domain)}
        }
        Localization.shared.language = .chinese
        check(Preferences.shared.smartScreenshotNames,"New preference should default to enabled")
        let image=fixture()
        let frame=CGRect(x:0,y:0,width:1200,height:800)
        let capture=DisplaySnapshot(id:1,frame:frame,image:image,capturedAt:0)
        let crop=try CaptureBackend.crop(CGRect(x:70,y:120,width:680,height:180),from:[capture])
        let date=Date(timeIntervalSince1970:1800000000)
        let generated=ScreenshotNaming.suggestedName(for:image,enabled:true,date:date)
        let partial=ScreenshotNaming.suggestedName(for:crop,enabled:true,date:date)
        let plain=ScreenshotNaming.suggestedName(for:image,enabled:false,date:date)
        print("Names:",generated,partial,plain)
        check(generated.hasPrefix("春季旅行计划_") && generated.hasSuffix(".png"),"Prominent Chinese heading")
        check(partial.hasPrefix("Design Review_"),"Only the crop may contribute text")
        check(plain.hasPrefix("Snapliq_") && !plain.contains("春季"),"Disabled naming")
        check(ScreenshotNaming.subject([("animal",0.97),("bird",0.97),("owl",0.96)])=="猫头鹰","Specific image class")
        check(ScreenshotNaming.subject([("animal",0.03)])==nil,"Low confidence label")
        let animalURL=URL(fileURLWithPath:"/Library/User Pictures/Animals/Penguin.heic")
        if FileManager.default.fileExists(atPath:animalURL.path),
           let source=CGImageSourceCreateWithURL(animalURL as CFURL,nil),let bird=CGImageSourceCreateImageAtIndex(source,0,nil) {
            let name=ScreenshotNaming.suggestedName(for:bird,enabled:true)
            print("Local no-text image classification:",name)
            check(["企鹅","鸟类","动物"].contains(where:{name.hasPrefix($0)}),"Local no-text photo")
        }
        let roots=CommandLine.arguments.dropFirst().filter{!$0.hasPrefix("--")}.map{URL(fileURLWithPath:$0,isDirectory:true)}
        for folder in roots {try checkDisk(folder,image:crop)}
        let display2=DisplaySnapshot(id:2,frame:frame.offsetBy(dx:-1200,dy:0),image:image,capturedAt:0)
        let region=SelectionSession(snapshots:[capture,display2],started:now(),mode:.region,candidates:[])
        region.hover(at:.init(x:-500,y:20));region.candidate=CGRect(x:-1000,y:30,width:100,height:100)
        check(region.exportRect==display2.frame && region.selection==nil,"Hover must not export another window")
        region.hover(at:.init(x:20,y:20));check(region.exportRect==frame,"Monitor follow")
        let win=SelectionSession(snapshots:[capture],started:now(),mode:.window,candidates:[])
        check(win.exportRect==nil,"Window capture cannot silently export the entire screen")
        let picker=SelectionSession(snapshots:[capture],started:now(),mode:.region,candidates:[],recordingSelection:true)
        picker.selection=frame;check(picker.exportRect==nil,"Recording must not export screenshots")
        print("PASS initial scope, hover, negative-origin display, window and recording guards")
        if CommandLine.arguments.contains("--ui"){
            try await ui(capture,root:roots.first!)
        }
    }
    @MainActor static func ui(_ capture:DisplaySnapshot,root:URL) async throws {
        func all(_ v:NSView)->[NSView]{[v]+v.subviews.flatMap(all)}
        func controls()->[NSButton]{
            NSApp.windows.filter(\.isVisible).compactMap(\.contentView).flatMap(all)
                .compactMap{$0 as? NSButton}.filter{!$0.isHiddenOrHasHiddenAncestor}
        }
        func control(_ id:String)->NSButton {
            guard let b=controls().first(where:{$0.accessibilityIdentifier()=="snapliq.selection."+id}) else{
                print("Found",controls().map(\.title))
                fatalError("Missing button: "+id)
            }
            return b
        }
        func preview(_ tag:String)async throws {
            guard let folder=ProcessInfo.processInfo.environment["SNAPLIQ_UI_PROOF"] else{return}
            let windows=[control("screenshotMode").window!,control("save").window!]
            let union=windows[0].frame.union(windows[1].frame).insetBy(dx:-14,dy:-14)
            for (style,background) in [(NSAppearance.Name.darkAqua,0.12),(NSAppearance.Name.aqua,0.83)]{
                windows.forEach{$0.appearance=NSAppearance(named:style);$0.displayIfNeeded()}
                try await Task.sleep(nanoseconds:300_000_000)
                let rep=NSBitmapImageRep(bitmapDataPlanes:nil,pixelsWide:Int(union.width)*2,pixelsHigh:Int(union.height)*2,
                    bitsPerSample:8,samplesPerPixel:4,hasAlpha:true,isPlanar:false,colorSpaceName:.deviceRGB,bytesPerRow:0,bitsPerPixel:0)!
                rep.size=union.size
                NSGraphicsContext.saveGraphicsState()
                NSGraphicsContext.current=NSGraphicsContext(bitmapImageRep:rep)
                NSColor(white:background,alpha:1).setFill();NSRect(origin:.zero,size:union.size).fill()
                for w in windows{
                    let v=w.contentView!
                    v.layoutSubtreeIfNeeded()
                    let b=v.bitmapImageRepForCachingDisplay(in:v.bounds)!
                    v.cacheDisplay(in:v.bounds,to:b)
                    let dest=w.frame.offsetBy(dx:-union.minX,dy:-union.minY)
                    NSColor(white:background>0.5 ? 0.92:0.18,alpha:1).setFill()
                    NSBezierPath(roundedRect:dest,xRadius:13,yRadius:13).fill()
                    NSImage(cgImage:b.cgImage!,size:dest.size).draw(in:dest)
                    w.appearance=nil
                }
                NSGraphicsContext.restoreGraphicsState()
                try rep.representation(using:.png,properties:[:])!.write(to:URL(fileURLWithPath:folder).appendingPathComponent(tag+"-"+style.rawValue+".png"))
            }
        }
        func verifyLayout(){
            for id in ["screenshotMode","recordMode","extractText","copyImage","airDrop","save","saveOptions","saveAs","cancel","done"] {
                let b=control(id),container=b.window!.contentView!
                container.layoutSubtreeIfNeeded()
                let bounds=b.convert(b.bounds,to:container)
                check(b.isEnabled && b.bounds.width+0.5>=b.intrinsicContentSize.width &&
                      container.bounds.insetBy(dx:-0.5,dy:-0.5).contains(bounds),"Inaccessible action: \(id) \(bounds) in \(container.bounds)")
            }
            check(!control("save").window!.frame.intersects(control("screenshotMode").window!.frame),"Overlapping bars")
        }
        func waitFor(_ predicate:()->Bool)async throws {
            for _ in 0..<200 {
                if predicate(){return}
                try await Task.sleep(nanoseconds:50_000_000)
            }
            check(false,"Timed out waiting for export")
        }
        let fm=FileManager.default
        let dir=root.appendingPathComponent("macOS save test "+UUID().uuidString,isDirectory:true)
        try fm.createDirectory(at:dir,withIntermediateDirectories:false)
        defer{try? fm.removeItem(at:dir)}
        try Preferences.shared.setFolder(dir)
        let session=SelectionSession(snapshots:[capture],started:now(),mode:.region,candidates:[])
        var finishes=0
        session.onFinish={_ in finishes+=1}
        session.present()
        check(session.selection==nil && session.exportRect==capture.frame,"Initial full screen without preselecting")
        verifyLayout()
        try await preview("zh")
        Localization.shared.language = .english;verifyLayout()
        try await preview("en")
        Localization.shared.language = .chinese;verifyLayout()
        var count=0
        session.chooseSaveURL={folder,name in
            count+=1
            let panel=ScreenshotSavePanel.make(folder:folder,name:name)
            check(panel.nameFieldStringValue.hasPrefix("春季旅行计划_"),"No prefilled screenshot filename")
            check(!panel.isVisible,"Save panel appeared in an isolated fixture")
            return nil
        }
        control("saveAs").performClick(nil)
        session.saveAs()
        try await waitFor{count>0}
        check(count==1 && finishes==0 && session.selection==nil,"Double click or cancel changed the session")
        verifyLayout()
        let a=CGPoint(x:70,y:120),b=CGPoint(x:750,y:300)
        session.down(at:a);session.drag(to:b);session.up(at:b)
        check(session.exportRect==CGRect(x:70,y:120,width:680,height:180),"First drag must select a new region")
        verifyLayout()
        session.chooseSaveURL={folder,name in
            count+=1
            check(name.hasPrefix("Design Review_"),"Save As used off-crop text")
            return dir.appendingPathComponent("manual.png")
        }
        let sentinel=Data("original".utf8)
        try sentinel.write(to:dir.appendingPathComponent("manual.png"))
        let panel=ScreenshotSavePanel.make(folder:dir,name:"manual.png")
        let delegate=ScreenshotSavePanelDelegate()
        check(delegate.panel(panel,userEnteredFilename:"manual.png",confirmed:true)=="manual_2.png","The panel delegate must suggest a distinct filename")
        check(delegate.panel(panel,userEnteredFilename:"manual",confirmed:true)=="manual_2","Extensionless panel name not protected")
        check(delegate.panel(panel,userEnteredFilename:"new",confirmed:true)=="new","Original user edit must survive")
        control("saveAs").performClick(nil)
        try await waitFor{finishes==1}
        check(try Data(contentsOf:dir.appendingPathComponent("manual.png"))==sentinel,"Manual rename overwrote a file")
        let saved=NSBitmapImageRep(data:try Data(contentsOf:dir.appendingPathComponent("manual_2.png")))!
        check(saved.pixelsWide==680 && saved.pixelsHigh==180 && count==2,"Incorrect saved crop")
        let quick=SelectionSession(snapshots:[capture],started:now(),mode:.region,candidates:[])
        quick.onFinish={_ in finishes+=1}
        quick.present();control("save").performClick(nil)
        try await waitFor{finishes==2}
        let name=try fm.contentsOfDirectory(atPath:dir.path).first{$0.hasPrefix("春季旅行计划_")}
        check(name != nil,"Quick Save didn't generate a name from full screen")
        let full=NSBitmapImageRep(data:try Data(contentsOf:dir.appendingPathComponent(name!)))!
        check(full.pixelsWide==1200 && full.pixelsHigh==800,"Full screen resolution")
        let extracted=SelectionSession(snapshots:[capture],started:now(),mode:.region,candidates:[])
        var extractedWidth=0
        extracted.onFinish={_ in finishes+=1}
        extracted.onExtractText={image in check(finishes==3,"Close before OCR");extractedWidth=image.width}
        extracted.present();control("extractText").performClick(nil)
        check(extractedWidth==1200 && controls().isEmpty,"Initial OCR failed or revived bars")
        let board=NSPasteboard.withUniqueName()
        defer{board.releaseGlobally()}
        for id in ["copyImage","done"] {
            let copy=SelectionSession(snapshots:[capture],started:now(),mode:.region,candidates:[])
            copy.copyToClipboard={try CaptureBackend.copy($0,to:board)}
            copy.present()
            if id=="done"{copy.down(at:a);copy.drag(to:b);copy.up(at:b)}
            control(id).performClick(nil)
            let result=board.data(forType:.png).flatMap{NSBitmapImageRep(data:$0)}
            let expectedWidth=id=="done" ? 680:1200
            check(result?.pixelsWide==expectedWidth && controls().isEmpty,"Image copy via "+id)
        }
        let narrowFrame=CGRect(x:0,y:0,width:420,height:640)
        let narrowSnapshot=DisplaySnapshot(id:1,frame:narrowFrame,image:capture.image,capturedAt:0)
        let narrow=SelectionSession(snapshots:[narrowSnapshot],started:now(),mode:.region,candidates:[])
        narrow.present();Localization.shared.language = .english;verifyLayout()
        try await preview("narrow")
        for w in [control("save").window!,control("screenshotMode").window!] {
            check(narrowFrame.contains(w.frame),"Toolbar outside narrow display: \(w.frame)")
        }
        narrow.cancel();Localization.shared.language = .chinese
        let cancelled=SelectionSession(snapshots:[capture],started:now(),mode:.region,candidates:[])
        cancelled.onFinish={_ in finishes+=1}
        cancelled.chooseSaveURL={_,_ in fatalError("Cancelled analysis must never show a panel")}
        cancelled.present();control("saveAs").performClick(nil);cancelled.cancel()
        try await Task.sleep(nanoseconds:400_000_000)
        check(finishes==4 && controls().isEmpty,"Late export resurrected the cancelled session")
        print("PASS real AppKit action buttons, both languages, full screen, save dialog prefill, cancellation and retry, selected crop, protection, OCR handoff")
    }
}
