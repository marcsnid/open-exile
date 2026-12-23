/*
 *  dlogutil.cpp
 *  BoE
 *
 *  Created by Celtic Minstrel on 11/05/09.
 *
 */

#include "choicedlog.hpp"

#include <functional>
#include "dialogxml/modern/modern.hpp"
#include "dialogxml/widgets/control.hpp"
#include "fileio/resmgr/res_dialog.hpp"

cChoiceDlog::cChoiceDlog(std::string file, std::vector<std::string> buttons, cDialog* p) : dlg(*ResMgr::dialogs.get(file), p) {
	using namespace std::placeholders;
	std::vector<std::string>::iterator iter = buttons.begin();
	while(iter != buttons.end()){
		dlg[*iter].attachClickHandler(std::bind(&cChoiceDlog::onClick,this,_1,_2));
		iter++;
	}
}

cChoiceDlog::cChoiceDlog(cDialog* p) : dlg(p) {}

cChoiceDlog::cChoiceDlog(std::string file, cDialog* p)
	: cChoiceDlog(file, {"okay"}, p) {}

// so that the caller can set up aspects of the dialog if necessary
cDialog* cChoiceDlog::operator->(){
	return &dlg;
}

std::string cChoiceDlog::show(){
	if(composited_dialogs()) {
		// The modern interface: the XML content is fed into the new engine.
		// The dialog was constructed from its XML file and customised by the
		// caller through operator->(); its live controls carry the content.
		// Dialogs with controls the engine cannot represent (fields, led
		// groups, stacks, ...) stay on the legacy widget path.
		if(moddlg::dialog_supported(dlg)) {
			moddlg::cSpec spec = moddlg::spec_from_dialog(dlg, dlg.getDefnId());
			if(!spec.buttons.empty())
				return moddlg::show(spec);
		}
		if(std::getenv("BOE_DEBUG_MODDLG"))
			std::cerr << "CHOICE legacy fallback: " << dlg.getDefnId() << std::endl;
	}
	dlg.run();
	return dlg.getResult<std::string>();
}

bool cChoiceDlog::onClick(cDialog& me, std::string id){
	me.setResult(id);
	me.toast(true);
	return true;
}
