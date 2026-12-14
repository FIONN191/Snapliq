import AppKit
import Vision

enum LocalOCR {
    static func request() throws -> VNRecognizeTextRequest {
        let request=VNRecognizeTextRequest()
        request.recognitionLevel = .accurate
        request.usesLanguageCorrection=true
        let available=try request.supportedRecognitionLanguages()
        request.recognitionLanguages=["zh-Hans","zh-Hant","en-US"].filter{available.contains($0)}
        return request
    }
    static func recognize(_ image:CGImage)throws->String {
        let request=try request()
        try VNImageRequestHandler(cgImage:image,options:[:]).perform([request])
        return (request.results ?? []).compactMap{$0.topCandidates(1).first?.string}.joined(separator:"\n")
    }
}
// OCR results outlive the capture session and do not restore its overlay on close.
final class OCRController {
    private var panels=[UUID:OCRPanel]()
    func present(_ image:CGImage){
        let id=UUID(),panel=OCRPanel(image:image)
        panels[id]=panel
        panel.onClose={ [weak self] in self?.panels.removeValue(forKey:id) }
    }
}
final class OCRPanel: NSWindowController, NSWindowDelegate, NSTextViewDelegate {
    private let textView = NSTextView()
    private let status = NSTextField(wrappingLabelWithString: "")
    private let copyButton = NSButton(title: "", target: nil, action: nil)
    private let saveButton = NSButton(title: "", target: nil, action: nil)
    private var inlineConstraints = [NSLayoutConstraint]()
    private var stackedConstraints = [NSLayoutConstraint]()
    private var stacked: Bool?
    private enum ResultStatus {
        case recognizing, empty, ready, copied, copyFailed, failed(String), vault(PromptVault.Outcome)
    }
    private var resultStatus = ResultStatus.recognizing
    private var generation = 0
    private var saving = false
    private var savedText: String?
    private let savePrompt: @MainActor (String) async -> PromptVault.Outcome
    var onClose: (() -> Void)?

    init(image: CGImage, savePrompt: @escaping @MainActor (String) async -> PromptVault.Outcome = PromptVault.save,
         present: Bool = true) {
        self.savePrompt = savePrompt
        let w = NSWindow(contentRect: .init(x: 0, y: 0, width: 600, height: 430),
                         styleMask: [.titled, .closable, .resizable], backing: .buffered, defer: false)
        w.isReleasedWhenClosed = false
        w.contentMinSize = NSSize(width: 360, height: 220)
        w.setAccessibilityIdentifier("snapliq.ocr.window")
        super.init(window: w)
        w.delegate = self
        NotificationCenter.default.addObserver(self, selector: #selector(refreshLanguage), name: .snapliqLanguageChanged, object: Localization.shared)
        let root = w.contentView!, scroll = NSScrollView()
        scroll.hasVerticalScroller = true
        scroll.borderType = .bezelBorder
        textView.isRichText = false
        textView.font = .systemFont(ofSize: 15)
        textView.isVerticallyResizable = true
        textView.autoresizingMask = [.width]
        textView.textContainer?.widthTracksTextView = true
        textView.textContainerInset = .init(width: 12, height: 12)
        textView.setAccessibilityIdentifier("snapliq.ocr.text")
        textView.delegate = self
        textView.isEditable = false
        scroll.documentView = textView

        copyButton.target = self
        copyButton.action = #selector(copyText)
        copyButton.setAccessibilityIdentifier("snapliq.ocr.copy")
        saveButton.target = self
        saveButton.action = #selector(saveToVault)
        saveButton.setAccessibilityIdentifier("snapliq.ocr.savePrompt")
        saveButton.image = NSImage(systemSymbolName: "tray.and.arrow.down", accessibilityDescription: nil)
        saveButton.imagePosition = .imageLeading
        for button in [saveButton, copyButton] {
            button.bezelStyle = .rounded
            button.setContentHuggingPriority(.required, for: .horizontal)
            button.setContentCompressionResistancePriority(.required, for: .horizontal)
        }
        status.font = .systemFont(ofSize: 12)
        status.textColor = .secondaryLabelColor
        status.maximumNumberOfLines = 2
        status.setAccessibilityIdentifier("snapliq.ocr.status")
        status.setContentHuggingPriority(.defaultLow, for: .horizontal)
        status.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        for v in [scroll, status, saveButton, copyButton] {
            v.translatesAutoresizingMaskIntoConstraints = false
            root.addSubview(v)
        }
        NSLayoutConstraint.activate([
            scroll.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 20),
            scroll.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -20),
            scroll.topAnchor.constraint(equalTo: root.topAnchor, constant: 20),
            copyButton.trailingAnchor.constraint(equalTo: scroll.trailingAnchor),
            copyButton.bottomAnchor.constraint(equalTo: root.bottomAnchor, constant: -20),
            saveButton.trailingAnchor.constraint(equalTo: copyButton.leadingAnchor, constant: -16),
            saveButton.centerYAnchor.constraint(equalTo: copyButton.centerYAnchor),
            status.leadingAnchor.constraint(equalTo: scroll.leadingAnchor),
        ])
        inlineConstraints = [
            status.centerYAnchor.constraint(equalTo: copyButton.centerYAnchor),
            status.trailingAnchor.constraint(equalTo: saveButton.leadingAnchor, constant: -12),
            scroll.bottomAnchor.constraint(equalTo: copyButton.topAnchor, constant: -20),
        ]
        stackedConstraints = [
            status.trailingAnchor.constraint(equalTo: scroll.trailingAnchor),
            status.bottomAnchor.constraint(equalTo: copyButton.topAnchor, constant: -12),
            scroll.bottomAnchor.constraint(equalTo: status.topAnchor, constant: -12),
        ]
        w.initialFirstResponder = textView
        refreshLanguage()
        if present { w.center(); showWindow(nil); NSApp.activate(ignoringOtherApps: true) }
        let token = generation
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let result = Result { try LocalOCR.recognize(image) }
            DispatchQueue.main.async { [weak self] in
                guard let self, self.generation == token else { return }
                self.textView.isEditable = true
                switch result {
                case .success(let text):
                    self.textView.string = text
                    self.resultStatus = self.body.isEmpty ? .empty : .ready
                case .failure(let error):
                    self.resultStatus = .failed(error.localizedDescription)
                }
                self.refreshLanguage()
            }
        }
    }
    required init?(coder: NSCoder) { fatalError() }
    private var body: String { textView.string.trimmingCharacters(in: .whitespacesAndNewlines) }

    func windowDidResize(_ notification: Notification) { layoutActions() }
    private func layoutActions() {
        guard let root = window?.contentView, !inlineConstraints.isEmpty else { return }
        let buttons = saveButton.intrinsicContentSize.width + copyButton.intrinsicContentSize.width + 16
        let narrow = root.bounds.width < buttons + 260
        guard stacked != narrow else { return }
        stacked = narrow
        NSLayoutConstraint.deactivate(narrow ? inlineConstraints : stackedConstraints)
        NSLayoutConstraint.activate(narrow ? stackedConstraints : inlineConstraints)
    }

    @objc private func refreshLanguage() {
        window?.title = L("提取文字 · \(Product.name)", "Extract Text · \(Product.name)")
        copyButton.title = L("复制文本", "Copy Text")
        saveButton.title = L("保存至 Prompt Vault Pro", "Save to Prompt Vault Pro")
        saveButton.toolTip = L("把编辑框中的全部文字存入「快速提示词」，无需复制。", "Save all the edited text to Quick Prompts without using the clipboard.")
        textView.setAccessibilityLabel(L("识别结果，可编辑", "Recognized text, editable"))
        let text = body
        copyButton.isEnabled = textView.isEditable && !text.isEmpty
        saveButton.isEnabled = copyButton.isEnabled && !saving && savedText != text
        status.stringValue = saving ? L("正在保存提示词…", "Saving prompt…") : statusMessage()
        status.toolTip = status.stringValue
        layoutActions()
    }

    private func statusMessage() -> String {
        switch resultStatus {
        case .recognizing: return L("正在本机识别中文和英文…", "Recognizing Chinese and English on this Mac…")
        case .empty: return L("暂无文字，可在这里输入。", "No text yet. Type here to begin.")
        case .ready: return L("可编辑后保存或复制。", "Edit, save or copy the text.")
        case .copied: return L("已复制文本", "Text copied")
        case .copyFailed: return L("剪贴板繁忙，请重试。", "The clipboard is busy. Try again.")
        case .failed(let reason): return L("识别失败，\(reason)", "Recognition failed. \(reason)")
        case .vault(.saved): return L("已存入「快速提示词」", "Saved to Quick Prompts")
        case .vault(.duplicate): return L("「快速提示词」中已存在", "Already in Quick Prompts")
        case .vault(.needsUpdate): return L("请将 Prompt Vault Pro 更新至 1.0.24 或更高版本。", "Update Prompt Vault Pro to 1.0.24 or later.")
        case .vault(.missing): return L("请先安装 Prompt Vault Pro。", "Install Prompt Vault Pro first.")
        case .vault(.unavailable): return L("请打开 Prompt Vault Pro 后重试。", "Open Prompt Vault Pro and retry.")
        case .vault(.tooLong): return L("文字超过 1 MB，请分段保存。", "Text exceeds 1 MB. Save in parts.")
        case .vault(.unconfirmed): return L("未收到保存确认，请重试。", "No confirmation. Please retry.")
        case .vault(.failed): return L("保存失败，文字已保留。", "Save failed. Your text is still here.")
        }
    }

    func textDidChange(_ notification: Notification) {
        resultStatus = body.isEmpty ? .empty : savedText == body ? .vault(.saved) : .ready
        refreshLanguage()
    }
    @objc private func saveToVault() {
        let submitted = body
        guard textView.isEditable, !submitted.isEmpty, !saving, submitted != savedText else { return }
        saving = true
        refreshLanguage()
        let token = generation, save = savePrompt
        Task { @MainActor [weak self] in
            let result = await save(submitted)
            guard let self, self.generation == token else { return }
            self.saving = false
            if result == .saved || result == .duplicate { self.savedText = submitted }
            // A late response only describes the version that was sent.
            if self.body == submitted { self.resultStatus = .vault(result) }
            self.refreshLanguage()
        }
    }
    @objc private func copyText() {
        guard copyButton.isEnabled else { return }
        let p = NSPasteboard.general
        p.clearContents()
        resultStatus = p.setString(textView.string, forType: .string) ? .copied : .copyFailed
        refreshLanguage()
    }
    func windowWillClose(_ notification: Notification) {
        generation += 1
        NotificationCenter.default.removeObserver(self)
        let done = onClose
        onClose = nil
        done?()
    }
}
final class AirDropTransfer:NSObject,NSSharingServiceDelegate {
    private var service:NSSharingService?
    private var file:URL?
    private var completion:((String?)->Void)?
    static var temporaryDirectory:URL {
        FileManager.default.temporaryDirectory.appendingPathComponent("Snapliq-AirDrop",isDirectory:true)
    }
    static func removeStaleFiles(){
        let fm=FileManager.default
        guard let files=try? fm.contentsOfDirectory(at:temporaryDirectory,includingPropertiesForKeys:[.contentModificationDateKey]) else{return}
        for f in files {
            if let date=(try? f.resourceValues(forKeys:[.contentModificationDateKey]))?.contentModificationDate,Date().timeIntervalSince(date)>86400{try? fm.removeItem(at:f)}
        }
    }
    func share(_ image:CGImage,completion:@escaping(String?)->Void){
        self.completion=completion
        do {
            let directory=Self.temporaryDirectory
            try FileManager.default.createDirectory(at:directory,withIntermediateDirectories:true)
            let file=directory.appendingPathComponent(UUID().uuidString+".png")
            try CaptureBackend.png(image).write(to:file,options:.withoutOverwriting);self.file=file
            guard let service=NSSharingService(named:.sendViaAirDrop),service.canPerform(withItems:[file]) else {
                finish(L("AirDrop 当前不可用，请检查系统 AirDrop 设置。","AirDrop is unavailable. Check the system AirDrop settings."));return
            }
            self.service=service;service.delegate=self;service.perform(withItems:[file])
        }catch{finish(L("AirDrop 准备失败：\(error.localizedDescription)","Unable to prepare AirDrop: \(error.localizedDescription)"))}
    }
    func sharingService(_ sharingService:NSSharingService,didShareItems items:[Any]){finish(nil)}
    func sharingService(_ sharingService:NSSharingService,didFailToShareItems items:[Any],error:Error){
        let e=error as NSError
        if e.domain==NSCocoaErrorDomain && e.code==NSUserCancelledError{finish(nil)}
        else{finish(L("AirDrop 未完成：\(error.localizedDescription)","AirDrop did not complete: \(error.localizedDescription)"))}
    }
    private func finish(_ error:String?){
        if let file=file{try? FileManager.default.removeItem(at:file)};file=nil
        service?.delegate=nil;service=nil;let done=completion;completion=nil;done?(error)
    }
    deinit {if let file=file{try? FileManager.default.removeItem(at:file)}}
}
