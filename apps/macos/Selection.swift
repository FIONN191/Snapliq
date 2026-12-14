import AppKit
import QuartzCore
enum SelectionMode {case region,window,screen}
final class SelectionWindow:NSWindow {
    override var canBecomeKey:Bool{true}
    override var canBecomeMain:Bool{false}
}
final class SelectionView:NSView {
    unowned let session:SelectionSession
    let snapshot:DisplaySnapshot
    private var tracking:NSTrackingArea?
    init(session:SelectionSession,snapshot:DisplaySnapshot){
        self.session=session;self.snapshot=snapshot
        super.init(frame:.init(origin:.zero,size:snapshot.frame.size))
    }
    required init?(coder:NSCoder){fatalError()}
    override var acceptsFirstResponder:Bool{true}
    override func updateTrackingAreas(){
        if let tracking=tracking{removeTrackingArea(tracking)}
        tracking=NSTrackingArea(rect:bounds,options:[.mouseMoved,.activeAlways,.inVisibleRect],owner:self)
        addTrackingArea(tracking!);super.updateTrackingAreas()
    }
    override func draw(_ dirtyRect:NSRect){
        let image=NSImage(cgImage:snapshot.image,size:bounds.size);image.draw(in:bounds)
        let path=NSBezierPath(rect:bounds)
        if let s=session.selection ?? session.candidate {
            let local=s.offsetBy(dx:-snapshot.frame.minX,dy:-snapshot.frame.minY)
            if local.intersects(bounds) {
                path.appendRect(local);path.windingRule = .evenOdd
            }
        }
        NSColor.black.withAlphaComponent(0.43).setFill();path.fill()
        guard let selected=session.selection ?? session.candidate else{return}
        let r=selected.offsetBy(dx:-snapshot.frame.minX,dy:-snapshot.frame.minY)
        NSColor.black.setStroke();let outer=NSBezierPath(rect:r);outer.lineWidth=3;outer.stroke()
        NSColor.white.setStroke();outer.lineWidth=1;outer.stroke()
        if session.selection != nil {
            let points=[CGPoint(x:r.minX,y:r.minY),.init(x:r.midX,y:r.minY),.init(x:r.maxX,y:r.minY),.init(x:r.maxX,y:r.midY),.init(x:r.maxX,y:r.maxY),.init(x:r.midX,y:r.maxY),.init(x:r.minX,y:r.maxY),.init(x:r.minX,y:r.midY)]
            for p in points {
                let h=NSBezierPath(ovalIn:.init(x:p.x-4,y:p.y-4,width:8,height:8))
                NSColor.black.setFill();h.fill();NSColor.white.setStroke();h.lineWidth=1.5;h.stroke()
            }
        }
        let size=session.pixelSize(selected)
        let text="\(size.0) × \(size.1) px"
        let attrs:[NSAttributedString.Key:Any]=[.font:NSFont.monospacedDigitSystemFont(ofSize:12,weight:.medium),.foregroundColor:NSColor.white]
        let textSize=(text as NSString).size(withAttributes:attrs)
        let box=CGRect(sl_clamp(CGRect(x:r.minX,y:r.maxY+8,width:textSize.width+16,height:26).sl,bounds.insetBy(dx:6,dy:6).sl))
        NSColor(white:0.1,alpha:0.92).setFill();NSBezierPath(roundedRect:box,xRadius:6,yRadius:6).fill()
        (text as NSString).draw(at:.init(x:box.minX+8,y:box.minY+6),withAttributes:attrs)
    }
    private func screenPoint(_ event:NSEvent)->CGPoint {
        window?.convertPoint(toScreen:event.locationInWindow) ?? NSEvent.mouseLocation
    }
    override func mouseDown(with event:NSEvent){session.down(at:screenPoint(event))}
    override func mouseDragged(with event:NSEvent){session.drag(to:screenPoint(event))}
    override func mouseUp(with event:NSEvent){session.up(at:screenPoint(event))}
    override func mouseMoved(with event:NSEvent){session.hover(at:screenPoint(event))}
    override func keyDown(with event:NSEvent){session.key(event)}
    override func resetCursorRects(){addCursorRect(bounds,cursor:.crosshair)}
}
final class SelectionSession:NSObject {
    let snapshots:[DisplaySnapshot]
    let started:Double
    let sessionID=UUID().uuidString
    var selection:CGRect?
    var candidate:CGRect?
    var onFinish:((String?)->Void)?
    var onRecord:((RecordingRegion?)->Void)?
    private(set) var restoresPreviousApplication=true
    var onExtractText:((CGImage)->Void)?
    private let recordingSelection:Bool
    private var transfer:AirDropTransfer?
    private var smart:SmartSelection?
    var onChooseFolder:(()->URL?)?
    private var windows=[SelectionWindow]()
    private var toolbar:NSPanel?
    private var toolbarSize=NSSize(width:590,height:44)
    private var modebar:NSPanel?
    private var activeFrame:CGRect?
    private var scopeLabel:NSTextField?
    private var modeButtons=[NSButton]()
    private var exportButtons=[NSButton]()
    private var actionStack:NSStackView?
    private var progressStack:NSStackView?
    private var progressLabel:NSTextField?
    private var cancelSaveButton:NSButton?
    private enum SaveStage {case naming,writing}
    private var saveStage:SaveStage?
    private var barsHidden=false
    private var finished=false
    var chooseSaveURL:(URL?,String)->URL?=ScreenshotSavePanel.choose
    var copyToClipboard:(CGImage)throws->Void={try CaptureBackend.copy($0)}
    private var startPoint=CGPoint.zero
    private var original:CGRect?
    private var handle:Int32 = -1
    private var moving=false
    private var dragging=false
    private var suspended=false
    private var exporting=false
    private var mode:SelectionMode
    private let candidates:[CGRect]
    var bounds:CGRect{snapshots.reduce(CGRect.null){$0.union($1.frame)}}
    init(snapshots:[DisplaySnapshot],started:Double,mode:SelectionMode,candidates:[DesktopWindowTarget],recordingSelection:Bool=false){
        self.recordingSelection=recordingSelection
        self.snapshots=snapshots;self.started=started;self.mode=mode;self.candidates=candidates.map(\.frame)
        super.init()
        if !candidates.isEmpty{smart=SmartSelection(targets:candidates)}
        activeFrame=(snapshots.first(where:{$0.frame.contains(NSEvent.mouseLocation)}) ?? snapshots.first)?.frame
        if mode == .screen{selection=activeFrame}
        if mode == .window{candidate=self.candidates.first(where:{$0.contains(NSEvent.mouseLocation)})}
    }
    func present(){
        NSApp.activate(ignoringOtherApps:true)
        for snapshot in snapshots {
            let window=SelectionWindow(contentRect:snapshot.frame,styleMask:.borderless,backing:.buffered,defer:false)
            window.isOpaque=true;window.backgroundColor = .black;window.hasShadow=false
            window.level=NSWindow.Level(rawValue:NSWindow.Level.statusBar.rawValue+1)
            window.collectionBehavior=[.canJoinAllSpaces,.fullScreenAuxiliary]
            window.isReleasedWhenClosed=false;window.acceptsMouseMovedEvents=true
            let v=SelectionView(session:self,snapshot:snapshot);window.contentView=v
            window.orderFrontRegardless();window.makeFirstResponder(v);window.displayIfNeeded()
            windows.append(window)
        }
        let key=windows.first(where:{$0.frame.contains(NSEvent.mouseLocation)}) ?? windows.first
        key?.makeKey();key?.makeFirstResponder(key?.contentView)
        buildBars();refresh()
        CATransaction.flush()
        DispatchQueue.main.async{ [weak self] in
            guard let self=self else{return}
            Metrics.shared.write("selectable",["session":self.sessionID,"ms":(now()-self.started)*1000,"measurement":"runloop_after_window_submission; physical presentation not measured"])
        }
        NotificationCenter.default.addObserver(self,selector:#selector(topologyChanged),name:NSApplication.didChangeScreenParametersNotification,object:nil)
        NotificationCenter.default.addObserver(self,selector:#selector(languageChanged),name:.snapliqLanguageChanged,object:Localization.shared)
        NSWorkspace.shared.notificationCenter.addObserver(self,selector:#selector(topologyChanged),name:NSWorkspace.willSleepNotification,object:nil)
    }
    func pixelSize(_ rect:CGRect)->(Int,Int){
        let parts=snapshots.filter{$0.frame.intersects(rect)}
        if parts.count==1 {
            let p=CGRect(sl_pixels(rect.sl,parts[0].frame.sl,Double(parts[0].image.width),Double(parts[0].image.height)))
            return (Int(p.width),Int(p.height))
        }
        let scale=parts.map(\.scale).max() ?? 1
        return (Int(ceil(rect.width*scale)),Int(ceil(rect.height*scale)))
    }
    private func bar(_ size:NSSize)->NSPanel{
        let p=OrbPanel(contentRect:.init(origin:.zero,size:size),styleMask:[.borderless,.nonactivatingPanel],backing:.buffered,defer:false)
        p.isOpaque=false;p.backgroundColor = .clear;p.hasShadow=true;p.hidesOnDeactivate=false;p.isReleasedWhenClosed=false
        p.level=NSWindow.Level(rawValue:NSWindow.Level.statusBar.rawValue+2)
        p.collectionBehavior=[.canJoinAllSpaces,.fullScreenAuxiliary]
        let material=materialView(radius:13);material.frame = .init(origin:.zero,size:size);p.contentView=material
        return p
    }
    private func button(_ title:String,_ selector:Selector,identifier:String?=nil,symbol:String?=nil)->NSButton{
        let b=NSButton(title:title,target:self,action:selector)
        b.bezelStyle = .recessed
        b.showsBorderOnlyWhileMouseInside=true
        b.font = .systemFont(ofSize:13,weight:.medium)
        if let symbol,let image=NSImage(systemSymbolName:symbol,accessibilityDescription:nil) {
            b.image=image
            b.imagePosition=title.isEmpty ? .imageOnly:.imageLeading
        }
        b.setAccessibilityIdentifier("snapliq.selection."+(identifier ?? NSStringFromSelector(selector)))
        b.setAccessibilityLabel(title)
        b.heightAnchor.constraint(greaterThanOrEqualToConstant:28).isActive=true
        return b
    }
    private func divider()->NSBox {
        let line=NSBox()
        line.boxType = .separator
        line.widthAnchor.constraint(equalToConstant:1).isActive=true
        line.heightAnchor.constraint(equalToConstant:20).isActive=true
        return line
    }
    private func row(_ views:[NSView],spacing:CGFloat=6)->NSStackView {
        let stack=NSStackView(views:views)
        stack.spacing=spacing;stack.orientation = .horizontal;stack.alignment = .centerY
        return stack
    }
    private func center(_ view:NSView,in panel:NSPanel) {
        let root=panel.contentView!
        view.translatesAutoresizingMaskIntoConstraints=false
        root.addSubview(view)
        NSLayoutConstraint.activate([view.centerXAnchor.constraint(equalTo:root.centerXAnchor),
                                     view.centerYAnchor.constraint(equalTo:root.centerYAnchor)])
    }
    private func buildBars(){
        let available=snapshots.map{visibleArea($0.frame).width}.min() ?? 800
        let cancelButton=button(L("取消","Cancel"),#selector(cancel))
        let modes:NSStackView
        let actions:NSStackView
        if recordingSelection {
            modes=row([NSTextField(labelWithString:L("框选录制区域 · 单个显示器","Select recording area · One display"))])
            actions=row([cancelButton,button(L("使用此区域 ↵","Use Area ↵"),#selector(recordMode))])
        } else {
            let capture=button(L("截图","Screenshot"),#selector(screenshotMode),symbol:"viewfinder")
            capture.toolTip=L("清除选区，重新框选","Clear the selection to draw a new one")
            capture.setButtonType(.pushOnPushOff);capture.state = .on
            capture.showsBorderOnlyWhileMouseInside=false
            let record=button(L("屏幕录制","Screen Recording"),#selector(recordMode),symbol:"record.circle")
            let scope=NSTextField(labelWithString:"")
            scope.font = .systemFont(ofSize:12,weight:.medium)
            scope.setAccessibilityIdentifier("snapliq.selection.scope")
            scopeLabel=scope
            let hints=[L("当前屏幕 · 拖动框选","Current screen · Drag to select"),L("当前选区","Selection"),L("请点选窗口","Select a window")]
            let hintWidth=hints.map{($0 as NSString).size(withAttributes:[.font:scope.font!]).width}.max() ?? 0
            scope.alignment = .center
            scope.widthAnchor.constraint(equalToConstant:ceil(hintWidth)+4).isActive=true
            let modeRow=row([capture,record],spacing:8)
            if modeRow.fittingSize.width+hintWidth+54<=available {
                modes=row([modeRow,divider(),scope],spacing:8)
            } else {
                modes=NSStackView(views:[modeRow,scope]);modes.orientation = .vertical
                modes.alignment = .centerX;modes.spacing=4
            }
            let icons=available>=700
            let extract=button(L("提取文字","Extract Text"),#selector(extractText),symbol:icons ? "text.viewfinder":nil)
            let copy=button(L("复制","Copy"),#selector(copyImage),symbol:icons ? "doc.on.doc":nil)
            let air=button("AirDrop",#selector(airDrop),symbol:icons ? "square.and.arrow.up":nil)
            let saveNow=button(L("保存","Save"),#selector(save),symbol:icons ? "square.and.arrow.down":nil)
            let options=button("",#selector(downloadMenu(_:)),identifier:"saveOptions",symbol:"chevron.down")
            options.setAccessibilityLabel(L("保存选项","Save options"))
            options.widthAnchor.constraint(greaterThanOrEqualToConstant:26).isActive=true
            options.toolTip=L("保存选项与默认保存位置","Save options and default folder")
            let saveElsewhere=button(L("另存为…","Save As…"),#selector(saveAs),symbol:icons ? "pencil.line":nil)
            let done=button(L("完成 ↵","Done ↵"),#selector(copyImage),identifier:"done")
            done.showsBorderOnlyWhileMouseInside=false
            copy.toolTip=L("复制图片 ⌘C","Copy image ⌘C")
            saveNow.toolTip=L("保存到默认文件夹 ⌘S","Save to default folder ⌘S")
            saveElsewhere.toolTip=L("选择保存位置 ⇧⌘S","Choose a location ⇧⌘S")
            let first:[NSView]=[extract,copy,air]
            let second:[NSView]=[row([saveNow,options],spacing:0),saveElsewhere,divider(),cancelButton,done]
            let single=row(first+[divider()]+second)
            if single.fittingSize.width+24<=available {actions=single}
            else {
                single.views.forEach{single.removeView($0)}
                let lower=row(second)
                var rows=[row(first),lower]
                if lower.fittingSize.width+24>available {
                    lower.views.forEach{lower.removeView($0)}
                    rows=[rows[0],row(Array(second.prefix(2))),row([cancelButton,done])]
                }
                actions=NSStackView(views:rows)
                actions.orientation = .vertical;actions.alignment = .centerX;actions.spacing=4
            }
            exportButtons=[extract,copy,air,saveNow,options,saveElsewhere,done]
            modeButtons=[capture,record]
        }
        let fit=actions.fittingSize
        toolbarSize=NSSize(width:ceil(fit.width)+24,height:max(44,ceil(fit.height)+16))
        let panel=bar(toolbarSize);toolbar=panel
        panel.setAccessibilityIdentifier("snapliq.selection.actions")
        center(actions,in:panel);actionStack=actions
        let status=NSTextField(labelWithString:"")
        status.font = .systemFont(ofSize:13,weight:.medium)
        status.setAccessibilityIdentifier("snapliq.selection.progress")
        let abort=button(L("取消","Cancel"),#selector(cancel),identifier:"cancelSave")
        let progress=row([status,abort],spacing:16)
        progress.isHidden=true;center(progress,in:panel)
        progressStack=progress;progressLabel=status;cancelSaveButton=abort
        let modePanel=bar(.init(width:ceil(modes.fittingSize.width)+28,height:max(44,ceil(modes.fittingSize.height)+16)))
        modebar=modePanel;modePanel.setAccessibilityIdentifier("snapliq.selection.modes")
        center(modes,in:modePanel)
        updateSaveState()
    }
    @objc private func languageChanged(){
        guard !finished else{return}
        toolbar?.close();modebar?.close();buildBars();refresh()
    }
    private func updateSaveState(){
        let saving=saveStage != nil
        actionStack?.isHidden=saving
        progressStack?.isHidden = !saving
        progressLabel?.stringValue=saveStage == .writing ? L("正在保存图片…","Saving image…"):L("正在生成文件名…","Preparing filename…")
        cancelSaveButton?.isHidden=saveStage == .writing
        modeButtons.forEach{$0.isEnabled = !saving}
    }
    /// A hover outline is just a suggestion. An unconfirmed window must never
    /// replace the intended display or expand a window-only request to full screen.
    var exportRect:CGRect? {
        guard !recordingSelection else{return nil}
        return selection ?? (mode == .region ? activeFrame:nil)
    }
    private func visibleArea(_ frame:CGRect) -> CGRect {
        let visible=NSScreen.screens.first(where:{$0.frame==frame})?.visibleFrame ?? frame
        return visible.insetBy(dx:8,dy:8)
    }
    func refresh(){
        for w in windows{w.contentView?.needsDisplay=true}
        guard !suspended,!finished,let activeFrame,let modebar,let toolbar else{return}
        let selectedDisplay=selection.flatMap{rect in
            snapshots.max(by:{$0.frame.intersection(rect).area < $1.frame.intersection(rect).area})
        }
        let screen=visibleArea(selectedDisplay?.frame ?? activeFrame)
        let origin=CGPoint(x:floor(screen.midX-modebar.frame.width/2),y:screen.maxY-modebar.frame.height-6)
        if modebar.frame.origin != origin{modebar.setFrameOrigin(origin)}
        if !barsHidden && !modebar.isVisible{modebar.orderFrontRegardless()}
        scopeLabel?.stringValue=selection != nil ? L("当前选区","Selection") :
            (mode == .window ? L("请点选窗口","Select a window"):L("当前屏幕 · 拖动框选","Current screen · Drag to select"))
        exportButtons.forEach{$0.isEnabled=exportRect != nil}
        if barsHidden || dragging || (recordingSelection && selection==nil) {
            toolbar.orderOut(nil)
            if barsHidden{modebar.orderOut(nil)}
            return
        }
        let target:CGRect
        if let s=selection {
            var r=CGRect(sl_toolbar(s.sl,screen.sl,toolbarSize.width,toolbarSize.height,12))
            if r.intersects(modebar.frame.insetBy(dx:-4,dy:-4)) {
                r.origin.y=max(screen.minY,modebar.frame.minY-toolbarSize.height-8)
            }
            target=r
        } else {
            target=CGRect(x:floor(screen.midX-toolbarSize.width/2),y:modebar.frame.minY-toolbarSize.height-8,
                          width:toolbarSize.width,height:toolbarSize.height)
        }
        if toolbar.frame != target{toolbar.setFrame(target,display:true)}
        if !toolbar.isVisible{toolbar.orderFrontRegardless()}
    }
    func down(at p:CGPoint){
        guard !exporting,!suspended,!finished else{return}
        if let frame=snapshots.first(where:{$0.frame.contains(p)})?.frame{activeFrame=frame}
        startPoint=p;original=selection;dragging=false;handle = -1;moving=false
        if let s=selection {
            handle=sl_handle(s.sl,p.sl,9)
            moving=handle<0 && s.contains(p)
            if !moving && handle<0{selection=nil;original=nil}
        }
    }
    func drag(to p:CGPoint){
        guard !exporting,!suspended,!finished else{return}
        if hypot(p.x-startPoint.x,p.y-startPoint.y)<3 && !dragging{return}
        dragging=true;candidate=nil
        if let s=original,handle>=0 {
            selection=CGRect(sl_intersect(sl_resize(s.sl,SLPoint(x:p.x-startPoint.x,y:p.y-startPoint.y),handle,1),bounds.sl))
        }else if let s=original,moving{
            selection=CGRect(sl_clamp(s.offsetBy(dx:p.x-startPoint.x,dy:p.y-startPoint.y).sl,bounds.sl))
        }else{
            mode = .region;selection=CGRect(sl_intersect(sl_normalize(startPoint.sl,p.sl),bounds.sl))
        }
        toolbar?.orderOut(nil)
        for w in windows{w.contentView?.needsDisplay=true}
    }
    func up(at p:CGPoint){
        guard !exporting,!suspended,!finished else{return}
        if !dragging,selection==nil,let candidate,candidate.contains(p){selection=candidate.intersection(bounds)}
        dragging=false;barsHidden=false
        if let s=selection,s.width<1||s.height<1{selection=nil}
        refresh()
    }
    func hover(at p:CGPoint){
        guard selection==nil,!dragging,!suspended,!exporting,!finished else{return}
        if let next=snapshots.first(where:{$0.frame.contains(p)})?.frame,next != activeFrame {
            activeFrame=next;refresh()
        }
        smart?.hit(p){ [weak self] next in
            guard let self=self,self.selection==nil,!self.dragging,!self.suspended,!self.exporting,!self.finished else{return}
            if next != self.candidate{self.candidate=next;self.refresh()}
        }
    }
    func key(_ e:NSEvent){
        guard !suspended,!finished else{return}
        if e.keyCode==53{cancel();return}
        guard !exporting,!dragging else{return}
        if e.keyCode==36 || e.keyCode==76{recordingSelection ? recordMode():copyImage();return}
        if recordingSelection,e.modifierFlags.contains(.command){return}
        if e.modifierFlags.contains(.command),e.charactersIgnoringModifiers=="c"{copyImage();return}
        if e.modifierFlags.contains(.command),e.charactersIgnoringModifiers?.lowercased()=="s"{
            e.modifierFlags.contains(.shift) ? saveAs():save();return
        }
        if e.charactersIgnoringModifiers=="h"{barsHidden.toggle();refresh();return}
        guard var r=selection else{return}
        let step:CGFloat=e.modifierFlags.contains(.shift) ? 10:1
        switch e.keyCode {
        case 123: if e.modifierFlags.contains(.option){r.size.width=max(1,r.width-step)}else{r.origin.x-=step}
        case 124: if e.modifierFlags.contains(.option){r.size.width+=step}else{r.origin.x+=step}
        case 125: if e.modifierFlags.contains(.option){r.size.height=max(1,r.height-step)}else{r.origin.y-=step}
        case 126: if e.modifierFlags.contains(.option){r.size.height+=step}else{r.origin.y+=step}
        default:return
        }
        selection=CGRect(sl_clamp(r.sl,bounds.sl));refresh()
    }
    private func hideForDialog(){
        suspended=true;windows.forEach{$0.orderOut(nil)};toolbar?.orderOut(nil);modebar?.orderOut(nil)
    }
    private func restoreAfterDialog(){
        guard !finished else{return}
        suspended=false;windows.forEach{$0.orderFrontRegardless()};windows.first?.makeKey();refresh()
    }
    private func failure(_ error:Error){hideForDialog();showError(error.localizedDescription);restoreAfterDialog()}
    @objc func copyImage(){
        guard !exporting,!suspended,!finished,let r=exportRect else{return}
        exporting=true;let t=now()
        do{
            let image=try CaptureBackend.crop(r,from:snapshots)
            try copyToClipboard(image)
            Metrics.shared.write("clipboard_complete",["session":sessionID,"ms":(now()-t)*1000,"width":image.width,"height":image.height])
            finish(L("已复制图片","Image copied"))
        }catch{exporting=false;failure(error)}
    }
    @objc func downloadMenu(_ sender:NSButton){
        guard !exporting,!suspended,!finished else{return}
        let m=NSMenu()
        for (title,action) in [(L("保存","Save"),#selector(save)),(L("另存为…","Save As…"),#selector(saveAs)),(L("默认保存位置设置…","Default Save Folder…"),#selector(chooseFolder))]{
            let item=NSMenuItem(title:title,action:action,keyEquivalent:"");item.target=self;m.addItem(item)
        }
        m.popUp(positioning:nil,at:.init(x:0,y:sender.bounds.maxY+6),in:sender)
    }
    @objc func chooseFolder(){
        hideForDialog();_ = onChooseFolder?();restoreAfterDialog()
    }
    @objc func save(){beginSave(asNew:false)}
    @objc func saveAs(){beginSave(asNew:true)}
    private func beginSave(asNew:Bool){
        guard let rect=exportRect,!exporting,!suspended,!finished else{return}
        var folder=Preferences.shared.folderURL
        if !asNew && folder==nil {
            hideForDialog();folder=onChooseFolder?();restoreAfterDialog()
            guard folder != nil,!finished else{return}
        }
        let image:CGImage
        do{image=try CaptureBackend.crop(rect,from:snapshots)}
        catch{failure(error);return}
        exporting=true
        if barsHidden{barsHidden=false;refresh()}
        saveStage = .naming;updateSaveState()
        let enabled=Preferences.shared.smartScreenshotNames
        let destination=folder
        let date=Date()
        DispatchQueue.global(qos:.userInitiated).async{[weak self] in
            let name=ScreenshotNaming.suggestedName(for:image,enabled:enabled,date:date)
            DispatchQueue.main.async{[weak self] in
                guard let self,!self.finished,self.saveStage == .naming else{return}
                let target:URL
                if asNew {
                    self.hideForDialog()
                    guard let url=self.chooseSaveURL(destination,name),!self.finished else{
                        self.resetSave();self.restoreAfterDialog();return
                    }
                    target=url
                } else if let destination {target=destination.appendingPathComponent(name)}
                else{self.resetSave();return}
                self.write(image,to:target)
            }
        }
    }
    private func resetSave(){exporting=false;saveStage=nil;updateSaveState()}
    private func write(_ image:CGImage,to url:URL){
        saveStage = .writing;updateSaveState()
        DispatchQueue.global(qos:.userInitiated).async{[weak self] in
            let result=Result{try CaptureBackend.save(image,to:url.deletingLastPathComponent(),fileName:url.lastPathComponent)}
            DispatchQueue.main.async{[weak self] in
                guard let self,!self.finished else{return}
                self.resetSave()
                switch result {
                case .success:self.finish(L("已保存图片","Image saved"))
                case .failure(let error):
                    self.failure(CaptureFailure.message(L("保存失败：\(error.localizedDescription)\n请检查磁盘连接、文件夹权限或剩余空间，也可以选择其他位置。","Unable to save: \(error.localizedDescription)\nCheck the drive connection, folder permissions and free space, or choose another location.")))
                }
            }
        }
    }
    @objc private func screenshotMode(){
        guard !exporting,!suspended,!finished else{return}
        modeButtons.first?.state = .on
        if let frame=snapshots.first(where:{$0.frame.contains(NSEvent.mouseLocation)})?.frame{activeFrame=frame}
        mode = .region;selection=nil;candidate=nil;barsHidden=false
        refresh()
    }
    @objc private func recordMode(){
        guard !exporting,!suspended,let action=onRecord else{return}
        if recordingSelection && selection==nil{NSSound.beep();return}
        do {
            let region=try selection.map{try RecordingRegion.resolve($0,snapshots:snapshots)}
            restoresPreviousApplication=false
            finish(nil)
            DispatchQueue.main.async{action(region)}
        }catch{failure(error)}
    }
    @objc private func extractText(){
        guard let r=exportRect,!exporting,!suspended,!finished,let presentOCR=onExtractText else{return}
        do {
            let image=try CaptureBackend.crop(r,from:snapshots)
            finish(nil)
            presentOCR(image)
        }catch{failure(error)}
    }
    @objc private func airDrop(){
        guard let r=exportRect,!exporting,!suspended,!finished else{return}
        do {
            let image=try CaptureBackend.crop(r,from:snapshots);hideForDialog()
            let transfer=AirDropTransfer();self.transfer=transfer
            transfer.share(image){[weak self] error in
                guard let self=self else{return};self.transfer=nil
                if let error=error{showError(error)};self.restoreAfterDialog()
            }
        }catch{failure(error)}
    }
    @objc func topologyChanged(){if saveStage == .writing{hideForDialog();return};finish(L("显示器变化或系统即将休眠，截图已取消","Capture cancelled because a display changed or the Mac is going to sleep."))}
    @objc func cancel(){if saveStage != .writing{finish(nil)}}
    func finish(_ message:String?){
        guard !finished else{return};finished=true
        smart?.cancel();smart=nil;onExtractText=nil;onRecord=nil;transfer=nil
        NotificationCenter.default.removeObserver(self);NSWorkspace.shared.notificationCenter.removeObserver(self)
        windows.forEach{$0.orderOut(nil);$0.close()};windows.removeAll()
        toolbar?.close();toolbar=nil;modebar?.close();modebar=nil
        let completion=onFinish;onFinish=nil;completion?(message)
    }
}
